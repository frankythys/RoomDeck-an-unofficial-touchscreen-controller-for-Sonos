// Streams an audio file to Sonos, with support for Range (needed for seeking).
// Sonos first asks for a small piece, then for the rest.

'use strict';

const fs = require('fs');
const path = require('path');

const MIME = {
  '.mp3': 'audio/mpeg',
  '.wma': 'audio/x-ms-wma',
  '.m4a': 'audio/mp4',
  '.flac': 'audio/flac',
  '.wav': 'audio/wav',
  '.ogg': 'audio/ogg',
};

function mimeFor(file) {
  return MIME[path.extname(file).toLowerCase()] || 'application/octet-stream';
}

// Handles one GET/HEAD for a file. absPath has already been checked.
function streamFile(absPath, req, res) {
  let stat;
  try {
    stat = fs.statSync(absPath);
  } catch {
    res.writeHead(404);
    return res.end('Not found');
  }

  const total = stat.size;
  const type = mimeFor(absPath);
  const range = req.headers.range;

  // Sonos sends a Range request; answer 206 with exactly that piece.
  if (range) {
    const m = /^bytes=(\d*)-(\d*)$/.exec(range);
    if (m) {
      let start = m[1] === '' ? null : Number(m[1]);
      let end = m[2] === '' ? total - 1 : Number(m[2]);
      if (start === null) {
        // "bytes=-N" = the last N bytes
        start = Math.max(0, total - end);
        end = total - 1;
      }
      if (start > end || start >= total) {
        res.writeHead(416, { 'Content-Range': `bytes */${total}` });
        return res.end();
      }
      res.writeHead(206, {
        'Content-Type': type,
        'Content-Range': `bytes ${start}-${end}/${total}`,
        'Accept-Ranges': 'bytes',
        'Content-Length': end - start + 1,
      });
      if (req.method === 'HEAD') return res.end();
      return fs.createReadStream(absPath, { start, end }).on('error', () => res.destroy()).pipe(res);
    }
  }

  res.writeHead(200, {
    'Content-Type': type,
    'Accept-Ranges': 'bytes',
    'Content-Length': total,
  });
  if (req.method === 'HEAD') return res.end();
  return fs.createReadStream(absPath).on('error', () => res.destroy()).pipe(res);
}

module.exports = { streamFile, mimeFor };
