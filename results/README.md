# Raw Results

This directory contains the results of hillclimbing runs, as well the results of exhaustive search via Branch & Bound for (size, wordlist) pairs where that's been completed.

All of these boards have been "canonicalized" to account for the various types of symmetry. See `boggle/canonicalize.py` for details.

The [hillclimber] has a few parameters (pool size, excluded letters). The relevant command is included at the top of each file.

The `most-words` directory contains the results of a search for boards with the most words, rather than the most points. This requires a patch to the `SCORES` array. See [`most-words` branch][mw]. `best-boards-44-enable2k.txt` lists every 4x4 board with 1,120 or more words, found via exhaustive search.

`best-boards-4x4.enable2k-powers.txt` lists the top 100 boards when each extra letter doubles a word's score (`--scoring powers` in [#212]). The first one is the same board as `rpqaselinifcoita`, which is how the paper and main README show it.

[#212]: https://github.com/danvk/hybrid-boggle/pull/212
[mw]: https://github.com/danvk/hybrid-boggle/tree/most-words
[hillclimber]: https://github.com/danvk/hybrid-boggle/blob/main/boggle/hillclimb.py
