# Archive recipe v1

`data/archive.recipe` describes how to transform a locally installed Steam 1.28.8.0 archive. It contains record references, changes to individual numeric fields and edits to lists of record indices. It does not contain a copy of a game archive. The tool reads and writes little-endian values. All indices are zero based.

The first line is `N2SE 1`. The rest of the file is a sequence of blocks in ascending order, one command per line. Tokens are separated by spaces. Integers are decimal.

| Line | Meaning |
|---|---|
| `B id tail` | Start a weapon block. `tail` is the additional zero padding in bytes at the end of its last action row, beyond normal 16-byte alignment. |
| `D table dst base [offset value]...` | Clone one record from the same table and set individual bytes. Table 1 contains 176-byte actions, 2 contains 128-byte events, 3 contains 64-byte condition records. `base` below the original table size always indexes the **unmodified** input. A larger index selects a previously appended record. The destination replaces one original entry or appends at exactly the next available index. Each destination is written once. |
| `R row extra [tokens...]` | Replace the list of condition indices for an action. Existing rows keep their original event prefix and require `extra=0`. New rows are appended in order, taking the next `extra` event indices consecutively after the original event table. |
| `E` | Finish the block. |

Each nonnegative token in an R line appends one condition index. A negative token `-k` consumes one more integer `n` and copies `n` consecutive **entries** from the unmodified row's list, starting at its zero-based position `k-1`. For example, `R 12 0 -1 4 8000 -5 2` uses positions 0–3, adds condition 8000, then uses positions 4–5. Untouched rows keep both lists. Appended rows have no original list.

Rebuild the first section using its original 48-byte header, updating length minus 16 at +0, action count at +4, event count at +8, condition count at +12 and total condition references at +14. Each row consists of its event count and indices followed by its condition count and indices, all u16. The u16 byte lengths after the header and the rows themselves are padded to 16-byte boundaries. Keep sections 4–6 unchanged. Rebuild the seven section offsets and lengths from byte 60. Repack the 520 directory entries in order with 2048-byte alignment, updating file size, block offsets, both sizes and the sizes at 8 + 12 × id in the load index. Copy the order index from the same local game.

Production uses blocks 290–294 and 296–301 only. The builder verifies the exact input and output hashes before offering any files for installation. The three output files are a set. A modified recipe requires rebuilding the associated input signatures and updating the expected hashes for the new version.
