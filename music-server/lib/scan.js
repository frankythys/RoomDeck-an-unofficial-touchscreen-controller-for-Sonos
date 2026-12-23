// Reads the music folder and builds an index: albums, artists, tracks.
// Walks ALL subfolders (artist -> album -> cd), not just the top level.
// Uses folder and file names (see parse.js), not ID3 tags: that takes minutes
// instead of hours on a slow NAS.

'use strict';

const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { isAudioFile, isArtwork, parseFolder, isDiscFolder, parseTrack } = require('./parse');

function shortId(text) {
  return crypto.createHash('sha1').update(text).digest('hex').slice(0, 16);
}

// Makes one album from a folder that contains tracks.
// relDir = path from the music folder (with /), parsed = { artist, album, isCompilation }.
function buildAlbum(absDir, relDir, audioNames, artNames, parsed) {
  const tracks = [];
  for (const name of audioNames) {
    const t = parseTrack(name, parsed.artist);
    tracks.push({
      id: shortId(relDir + '/' + name),
      title: t.title || name,
      artist: t.artist || parsed.artist || 'Unknown',
      album: parsed.album,
      track: t.track,
      file: relDir + '/' + name,
    });
  }
  tracks.sort((a, b) => (a.track ?? 9999) - (b.track ?? 9999) || a.title.localeCompare(b.title));
  const art = artNames[0] || null;
  return {
    id: shortId(relDir),
    album: parsed.album,
    artist: parsed.artist || 'Various artists',
    isCompilation: parsed.isCompilation,
    art: art ? relDir + '/' + art : null,
    tracks,
  };
}

// Reads the whole music folder recursively. onProgress(albumCount) is optional.
function scanLibrary(musicRoot, onProgress) {
  const albums = [];

  function walk(absDir, relDir, parentParsed) {
    let entries;
    try {
      entries = fs.readdirSync(absDir, { withFileTypes: true });
    } catch {
      return;
    }
    const audio = [];
    const art = [];
    const subdirs = [];
    for (const e of entries) {
      if (e.isDirectory()) subdirs.push(e.name);
      else if (isAudioFile(e.name)) audio.push(e.name);
      else if (isArtwork(e.name)) art.push(e.name);
    }

    const folderName = relDir === '' ? '' : path.basename(relDir);
    let parsed = null;
    if (folderName) {
      // A CD subfolder (CD 1) belongs to the album of the folder above it.
      parsed = isDiscFolder(folderName) && parentParsed
        ? { artist: parentParsed.artist, album: `${parentParsed.album} (${folderName})`, isCompilation: parentParsed.isCompilation }
        : parseFolder(folderName);
    }

    if (audio.length > 0 && parsed) {
      albums.push(buildAlbum(absDir, relDir, audio, art, parsed));
      if (onProgress && albums.length % 50 === 0) onProgress(albums.length);
    }

    subdirs.sort((a, b) => a.localeCompare(b, undefined, { sensitivity: 'base' }));
    for (const sd of subdirs) {
      walk(path.join(absDir, sd), relDir === '' ? sd : relDir + '/' + sd, parsed);
    }
  }

  try {
    fs.readdirSync(musicRoot);
  } catch (e) {
    throw new Error('Cannot read the music folder: ' + e.message);
  }
  walk(musicRoot, '', null);

  albums.sort((a, b) => a.album.localeCompare(b.album, undefined, { sensitivity: 'base' }));
  const trackCount = albums.reduce((sum, a) => sum + a.tracks.length, 0);
  return {
    version: 1,
    scannedAt: new Date().toISOString(),
    musicRoot,
    albumCount: albums.length,
    trackCount,
    albums,
  };
}

module.exports = { scanLibrary, buildAlbum, shortId };
