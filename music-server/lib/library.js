// Keeps the index in memory and answers the browse requests (artists, albums,
// tracks). Everything comes from memory: never waiting for the NAS.

'use strict';

const { parseTrack, looseTitle } = require('./parse');

function sortKey(s) {
  return (s || '').trim().toLowerCase();
}

// Restores XML/HTML entities (also escaped twice, e.g. "&amp;apos;" -> "'").
function decodeEntities(s) {
  let t = String(s);
  for (let i = 0; i < 2; i++) {
    t = t
      .replace(/&apos;/g, "'").replace(/&#39;/g, "'").replace(/&quot;/g, '"')
      .replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&amp;/g, '&');
  }
  return t;
}

class Library {
  constructor(index) {
    this.replace(index);
  }

  replace(index) {
    this.index = index || { albums: [], albumCount: 0, trackCount: 0, scannedAt: null };
    this._byAlbumId = new Map();
    this._byTrackId = new Map();
    for (const album of this.index.albums) {
      this._byAlbumId.set(album.id, album);
      for (const track of album.tracks) this._byTrackId.set(track.id, { track, album });
    }
  }

  get stats() {
    return {
      albumCount: this.index.albumCount,
      trackCount: this.index.trackCount,
      artistCount: this.artists().length,
      scannedAt: this.index.scannedAt,
    };
  }

  albums() {
    return [...this.index.albums]
      .sort((a, b) => sortKey(a.album).localeCompare(sortKey(b.album)))
      .map((a) => ({ id: a.id, album: a.album, artist: a.artist, trackCount: a.tracks.length, hasArt: Boolean(a.art) }));
  }

  artists() {
    const map = new Map();
    for (const a of this.index.albums) {
      const key = a.artist;
      if (!map.has(key)) map.set(key, { artist: key, albumCount: 0, trackCount: 0 });
      const e = map.get(key);
      e.albumCount++;
      e.trackCount += a.tracks.length;
    }
    return [...map.values()].sort((a, b) => sortKey(a.artist).localeCompare(sortKey(b.artist)));
  }

  albumsOfArtist(artist) {
    return this.albums().filter((a) => a.artist === artist);
  }

  album(id) {
    const a = this._byAlbumId.get(id);
    if (!a) return null;
    return { id: a.id, album: a.album, artist: a.artist, hasArt: Boolean(a.art), tracks: a.tracks };
  }

  albumRecord(id) {
    return this._byAlbumId.get(id) || null;
  }

  trackRecord(id) {
    return this._byTrackId.get(id) || null;
  }

  // Finds the track that belongs to a Sonos file name (e.g.
  // "01-Artist-Title.mp3"). First by exactly the same file name, otherwise by the
  // title in that name. Survives renamed folders.
  resolveFile(basename) {
    if (!basename) return null;
    if (!this._byFile) {
      this._byFile = new Map();
      this._byLoose = new Map();
      for (const a of this.index.albums) {
        for (const t of a.tracks) {
          const rec = { ...t, albumId: a.id };
          const name = t.file.split('/').pop().toLowerCase();
          if (!this._byFile.has(name)) this._byFile.set(name, rec);
          const lt = looseTitle(t.title);
          if (lt && !this._byLoose.has(lt)) this._byLoose.set(lt, rec);
        }
      }
    }
    const name = decodeEntities(basename);
    const direct = this._byFile.get(name.toLowerCase());
    if (direct) return direct;
    // Remove the track number and try the whole name and every part around " - ",
    // longest first (the title is usually the longest part). That way both
    // "Artist - Title" and "Title - Artist" match.
    // Remove a leading disc/track number: "1-01 ", "01 ", "12. ", "18-".
    const stem = name.replace(/\.[^.]+$/, '').replace(/^\s*(?:\d{1,2}\s*[-.]\s*)?\d{1,3}\s*[-.)\s]+\s*/, '');
    const parts = [stem, ...stem.split(/\s-\s|-/)].map((s) => s.trim().replace(/^\d{1,3}\s+/, '')).filter(Boolean);
    parts.sort((a, b) => b.length - a.length);
    for (const part of parts) {
      const lt = looseTitle(part);
      if (lt.length >= 5 && this._byLoose.has(lt)) return this._byLoose.get(lt);
    }
    return null;
  }

  // Albums whose name or artist contains the search text.
  searchAlbums(query, limit = 60) {
    const q = sortKey(query);
    if (!q) return [];
    const hits = [];
    for (const a of this.index.albums) {
      if (sortKey(a.album).includes(q) || sortKey(a.artist).includes(q)) {
        hits.push({ id: a.id, album: a.album, artist: a.artist, trackCount: a.tracks.length, hasArt: Boolean(a.art) });
        if (hits.length >= limit) break;
      }
    }
    return hits;
  }

  // Artists whose name contains the search text.
  searchArtists(query, limit = 60) {
    const q = sortKey(query);
    if (!q) return [];
    return this.artists().filter((a) => sortKey(a.artist).includes(q)).slice(0, limit);
  }

  // Finds tracks by title, artist or album.
  search(query, limit = 200) {
    const q = sortKey(query);
    if (!q) return [];
    const hits = [];
    for (const a of this.index.albums) {
      for (const t of a.tracks) {
        if (sortKey(t.title).includes(q) || sortKey(t.artist).includes(q) || sortKey(t.album).includes(q)) {
          hits.push(t);
          if (hits.length >= limit) return hits;
        }
      }
    }
    return hits;
  }

  // All tracks, sorted by title, in pages.
  tracks(offset, limit) {
    if (!this._allTracks) {
      this._allTracks = [];
      for (const a of this.index.albums) for (const t of a.tracks) this._allTracks.push(t);
      this._allTracks.sort((x, y) => sortKey(x.title).localeCompare(sortKey(y.title)));
    }
    return { total: this._allTracks.length, items: this._allTracks.slice(offset, offset + limit) };
  }
}

module.exports = { Library, sortKey };
