// RoomDeck music server: plays the music on an old NAS on Sonos.
//
// Reads the music folder once (the folder is MUSIC_ROOT), keeps the index in a
// file, and:
//   - lets the touchscreen browse (JSON API, always from memory = fast);
//   - streams the tracks to Sonos (with Range, so seeking works).
//
// Runs on any computer with Node.js, for example a Raspberry Pi.

'use strict';

const http = require('http');
const path = require('path');
const fs = require('fs');

const { scanLibrary } = require('./lib/scan');
const { IndexStore } = require('./lib/store');
const { Library } = require('./lib/library');
const { streamFile } = require('./lib/stream');

const PORT = Number(process.env.PORT || 8970);
// The music folder. On Windows a network share works too: //192.168.0.10/Music
const MUSIC_ROOT = process.env.MUSIC_ROOT || process.argv[2];
// Optional second copy of the index, for example on the NAS itself.
const NAS_INDEX = process.env.NAS_INDEX || '';
const LOCAL_INDEX = process.env.LOCAL_INDEX || path.join(__dirname, 'index.local.json');

if (!MUSIC_ROOT) {
  console.error('Usage: node server.js <music folder>');
  process.exit(1);
}

const store = new IndexStore({ nasIndexPath: NAS_INDEX, localIndexPath: LOCAL_INDEX });
const library = new Library(store.load());
let scanning = false;

function json(res, code, data) {
  const body = JSON.stringify(data);
  res.writeHead(code, { 'Content-Type': 'application/json; charset=utf-8', 'Access-Control-Allow-Origin': '*' });
  res.end(body);
}

// Safe absolute path inside MUSIC_ROOT (no escape through ../).
function safePath(relFromRoot) {
  const abs = path.resolve(MUSIC_ROOT, relFromRoot);
  const root = path.resolve(MUSIC_ROOT);
  if (abs !== root && !abs.startsWith(root + path.sep)) return null;
  return abs;
}

async function rescan() {
  if (scanning) return { started: false, reason: 'busy' };
  scanning = true;
  try {
    const index = scanLibrary(MUSIC_ROOT);
    library.replace(index);
    const saved = store.save(index);
    return { started: true, albumCount: index.albumCount, trackCount: index.trackCount, saved };
  } finally {
    scanning = false;
  }
}

const server = http.createServer((req, res) => {
  const url = new URL(req.url, 'http://localhost');
  const parts = url.pathname.split('/').filter(Boolean);

  // --- Browsing ---
  if (url.pathname === '/api/status') {
    return json(res, 200, { ok: true, scanning, ...library.stats });
  }
  if (url.pathname === '/api/albums') {
    return json(res, 200, { ok: true, albums: library.albums() });
  }
  if (url.pathname === '/api/artists') {
    return json(res, 200, { ok: true, artists: library.artists() });
  }
  if (parts[0] === 'api' && parts[1] === 'artist' && parts[3] === 'albums') {
    const artist = decodeURIComponent(parts[2]);
    return json(res, 200, { ok: true, artist, albums: library.albumsOfArtist(artist) });
  }
  if (parts[0] === 'api' && parts[1] === 'album' && parts[2]) {
    const album = library.album(parts[2]);
    if (!album) return json(res, 404, { ok: false, error: 'Album not found' });
    return json(res, 200, { ok: true, ...album });
  }
  if (url.pathname === '/api/tracks') {
    const offset = Number(url.searchParams.get('offset') || 0);
    const limit = Math.min(Number(url.searchParams.get('limit') || 200), 1000);
    return json(res, 200, { ok: true, ...library.tracks(offset, limit) });
  }
  if (url.pathname === '/api/search') {
    const q = url.searchParams.get('q') || '';
    const limit = Math.min(Number(url.searchParams.get('limit') || 200), 1000);
    return json(res, 200, {
      ok: true,
      items: library.search(q, limit),
      albums: library.searchAlbums(q),
      artists: library.searchArtists(q),
    });
  }
  // Matches a list of Sonos file names against the index (for playlists).
  if (url.pathname === '/api/resolve' && req.method === 'POST') {
    let body = '';
    req.on('data', (c) => { body += c; });
    req.on('end', () => {
      try {
        const files = JSON.parse(body).files || [];
        const tracks = files.map((f) => library.resolveFile(f));
        json(res, 200, { ok: true, tracks });
      } catch (e) {
        json(res, 400, { ok: false, error: e.message });
      }
    });
    return;
  }

  if (url.pathname === '/api/rescan' && req.method === 'POST') {
    rescan().then((r) => json(res, 200, { ok: true, ...r })).catch((e) => json(res, 500, { ok: false, error: e.message }));
    return;
  }

  // --- Streaming (Sonos) ---
  if (parts[0] === 'stream' && parts[1]) {
    const rec = library.trackRecord(parts[1]);
    if (!rec) { res.writeHead(404); return res.end('Track not found'); }
    const abs = safePath(rec.track.file);
    if (!abs) { res.writeHead(403); return res.end('Invalid path'); }
    return streamFile(abs, req, res);
  }

  // --- Album cover ---
  if (parts[0] === 'art' && parts[1]) {
    const rec = library.albumRecord(parts[1]);
    if (!rec || !rec.art) { res.writeHead(404); return res.end(); }
    const abs = safePath(rec.art);
    if (!abs) { res.writeHead(403); return res.end(); }
    try {
      res.writeHead(200, { 'Content-Type': 'image/jpeg', 'Access-Control-Allow-Origin': '*' });
      return fs.createReadStream(abs).on('error', () => res.destroy()).pipe(res);
    } catch {
      res.writeHead(404); return res.end();
    }
  }

  res.writeHead(404, { 'Content-Type': 'text/plain' });
  res.end('Unknown route');
});

server.listen(PORT, () => {
  console.log(`RoomDeck music server on port ${PORT}`);
  console.log(`Music: ${MUSIC_ROOT}`);
  console.log(`Index: ${library.stats.trackCount} tracks (scanned ${library.stats.scannedAt || 'not yet'})`);
  if (library.stats.trackCount === 0) {
    console.log('No index yet, scanning your music. This can take a few minutes...');
    rescan().then((r) => console.log('Scan finished:', r.trackCount, 'tracks')).catch((e) => console.error('Scan failed:', e.message));
  }
});
