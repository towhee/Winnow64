# Learned highlight fill fixtures

These are the oracle fixtures for `ImageFormats/Raw/highlightfill.cpp`, the port of
greycard's learned highlight fill (greycard trial A2). `tests/unit/tst_highlightfill.cpp`
reads them.

They come from greycard (github.com/jessolmstead/greycard @6986f89, Copyright Jess
Olmstead, GPL-3.0-or-later; see THIRD_PARTY_NOTICES.md):

- The scene folders and `weights/` are from
  `crates/greycard-core/tests/fixtures/highlight_fill/`. The oracle
  (`scripts/highlight-fill-oracle/oracle.py`) wrote them with a random-seeded
  checkpoint.
- `hl-1/` is from `crates/greycard-ai/src/highlight/hl-1-fill/`. It holds the same
  oracle's fields and filled pixels with the trained hl-1 weights, which are also in
  `ImageFormats/Raw/HighlightFill/hl-1.bin`.

`scenes.txt` says what each scene exercises. Winnow carries a subset: the f = 3 scenes,
`sky`, `depth_tie`, `headroom` and `xtrans` are left out. X-Trans is left out because
the trial is Bayer only.

Each folder has a `manifest.txt` with one line per array (`name dtype dims...`). Each
array is `name.bin`, raw little-endian in C order. SPEC.md, "Fixture format and
layouts", has the details.
