# ARM64 decoder emulation for the Linux build

`arm64_emu.py` and `oodle_emu.py` are taken unchanged from NX2Apple (`frontend-qt/nspb_qt/win/`, commit `d6f1a733c`; `oodle_emu.py` updated 2026-12-31 for the legacy LZNA flag of `DM_OODLE_SERVE`, MIT, see `LICENSE-NX2Apple`). They run the game's own Oodle / LZ5 decoder, which is ARM64 code in its `main` module, under Unicorn. They speak the same tool-mode protocols as the Mac host's `dm/host/hle_oodle.c`:

- `DM_OODLE_SERVE=1`: requests on stdin, answers on stdout (`shader_split.py`, `uepak.OodleHost`).
- `DM_OODLE_JOB=<file>`: one job file in, `<file>.out` back (the NSP script's Unreal shader decode).

`linux/libexec/oodle-host` is the program the NSP script starts in place of the Mac host for these steps (`oodle_host()` in `scripts/build_ipa_from_nsp.py`). Large jobs are split across worker processes: `NXN_OODLE_WORKERS` sets their number, otherwise `J`, at most 8. Each worker holds the game's `main` module and the emulated heap, so keep it low when memory is tight.

Only the decoder runs here. Steps that boot the whole game (run-time shader captures, the heap check, the prewarm host) still need a Mac with Apple silicon.

To update: copy both files from NX2Apple's `frontend-qt/nspb_qt/win/` and change the commit above.
