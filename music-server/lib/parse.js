// Gets artist, album and title from the folder and file names.
// ID3 tags are not used. These names are understood:
//   folder = "ARTIST__ALBUM", "Artist - Album" or just "ALBUM" (compilations)
//   file   = "NN-Artist-Title.mp3", "NN - Title.mp3" or "Artist - NN - Title.mp3"

'use strict';

const AUDIO_EXTENSIONS = ['.mp3', '.wma', '.m4a', '.flac', '.wav', '.ogg'];

function isAudioFile(name) {
  const dot = name.lastIndexOf('.');
  if (dot < 0) return false;
  return AUDIO_EXTENSIONS.includes(name.slice(dot).toLowerCase());
}

// Name of an album folder -> { artist, album, isCompilation }. In this order:
//   1. "ARTIST__ALBUM"             (fixed separator, reliable)
//   2. "NNNN - Artist - Album"     (with a number in front)
//   3. "Artist - Album"            (space, dash, space)
//   4. "ALBUM"                     (compilation, no artist)
function parseFolder(folderName) {
  const name = folderName.trim();
  const sep = name.indexOf('__');
  if (sep >= 0) {
    return { artist: name.slice(0, sep).trim(), album: name.slice(sep + 2).trim(), isCompilation: false };
  }
  // Remove an optional number in front ("0255 - ").
  const numbered = name.match(/^\d+\s*-\s*(.+)$/);
  const rest = numbered ? numbered[1].trim() : name;
  // Split at " - " (with spaces): artist - album.
  const dash = rest.indexOf(' - ');
  if (dash > 0) {
    return { artist: rest.slice(0, dash).trim(), album: rest.slice(dash + 3).trim(), isCompilation: false };
  }
  return { artist: '', album: rest, isCompilation: true };
}

// Is this a CD subfolder (CD 1, Disc 2, Part 1, ...)? Then it belongs to the album above it.
function isDiscFolder(name) {
  return /^(cd|disc|disk|deel|part|schijf)\s*\.?\s*\d+/i.test(name.trim());
}

// Gets the track number and the rest from a file name (without extension).
// "18-Some Artist-Some Title" -> { track: 18, rest: "Some Artist-Some Title" }
function splitTrackNumber(stem) {
  const m = stem.match(/^\s*(\d{1,3})\s*[-._)]+\s*(.*)$/);
  if (!m) return { track: null, rest: stem.trim() };
  return { track: Number(m[1]), rest: m[2].trim() };
}

// Title and artist of one track. Two kinds of names occur:
//   A: "NN-Artist-Title"             or "NN- Title"
//   B: "Artist - [Album - ] NN - Title"
// folderArtist = the artist from the folder name ('' for a compilation).
function parseTrack(fileName, folderArtist) {
  const stem = fileName.replace(/\.[^.]+$/, '');

  // Kind B: the track number is between " - ... - ". Everything after it is the title.
  const mid = stem.match(/^(.*?) - (\d{1,3}) - (.+)$/);
  if (mid) {
    const artist = mid[1].split(' - ')[0].trim();
    return { track: Number(mid[2]), artist: artist || folderArtist, title: mid[3].trim() };
  }

  // Kind A: optional track number, then "Artist-Title" or just "Title".
  const lead = stem.match(/^\s*(\d{1,3})\s*[-._) ]+\s*(.*)$/);
  const track = lead ? Number(lead[1]) : null;
  const rest = (lead ? lead[2] : stem).trim();

  // Split at " - " (with spaces) or else at the first "-": left = artist, right = title.
  const spaced = rest.indexOf(' - ');
  const sep = spaced >= 0 ? spaced : rest.indexOf('-');
  const sepLen = spaced >= 0 ? 3 : 1;
  if (sep > 0) {
    return { track, artist: rest.slice(0, sep).trim(), title: rest.slice(sep + sepLen).trim() };
  }
  return { track, artist: folderArtist, title: rest };
}

const ACCENTS = {
  'á': 'a', 'à': 'a', 'â': 'a', 'ä': 'a', 'ã': 'a', 'å': 'a', 'é': 'e', 'è': 'e', 'ê': 'e', 'ë': 'e',
  'í': 'i', 'ì': 'i', 'î': 'i', 'ï': 'i', 'ó': 'o', 'ò': 'o', 'ô': 'o', 'ö': 'o', 'õ': 'o',
  'ú': 'u', 'ù': 'u', 'û': 'u', 'ü': 'u', 'ç': 'c', 'ñ': 'n', 'ø': 'o',
};

// Strongly simplified title to bridge small differences (accents, punctuation,
// "feat.", "(Radio Edit)").
function looseTitle(s) {
  let t = String(s).toLowerCase();
  for (const [k, v] of Object.entries(ACCENTS)) t = t.split(k).join(v);
  t = t.replace(/\(.*?\)/g, ' ').replace(/\[.*?\]/g, ' ');
  t = t.replace(/\b(feat|ft|featuring|with)\b.*/g, ' ');
  t = t.replace(/['`´’]/g, '');
  t = t.replace(/[^a-z0-9 ]/g, ' ').replace(/\s+/g, ' ').trim();
  return t;
}

// The first picture in a folder is the album cover.
function isArtwork(name) {
  return /\.(jpe?g|png|bmp|gif)$/i.test(name);
}

module.exports = { AUDIO_EXTENSIONS, isAudioFile, parseFolder, isDiscFolder, splitTrackNumber, parseTrack, looseTitle, isArtwork };
