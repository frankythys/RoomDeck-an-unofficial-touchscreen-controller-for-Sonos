// Stores the index: a local copy and, if you like, a second copy elsewhere (for
// example on the NAS).

'use strict';

const fs = require('fs');
const path = require('path');

class IndexStore {
  constructor({ nasIndexPath, localIndexPath }) {
    this.nasIndexPath = nasIndexPath;
    this.localIndexPath = localIndexPath;
  }

  // Loads the index: first the second copy, then the local one, otherwise null.
  load() {
    for (const p of [this.nasIndexPath, this.localIndexPath]) {
      if (!p) continue;
      try {
        return JSON.parse(fs.readFileSync(p, 'utf8'));
      } catch {
        // try the next source
      }
    }
    return null;
  }

  // Writes the index to both places. A failed write is not fatal.
  save(index) {
    const text = JSON.stringify(index);
    const results = { nas: false, local: false };
    for (const key of ['nas', 'local']) {
      const p = key === 'nas' ? this.nasIndexPath : this.localIndexPath;
      if (!p) continue;
      try {
        fs.mkdirSync(path.dirname(p), { recursive: true });
        fs.writeFileSync(p, text);
        results[key] = true;
      } catch {
        // the other place is enough
      }
    }
    return results;
  }
}

module.exports = { IndexStore };
