# Contributing to JUI

Thanks for helping. Bug reports, fixes, docs, examples and new platform work
are all welcome.

## Build and test

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Hardware tests open real windows. Run them on a desktop session, not over a
headless remote connection. A test that cannot get a GPU reports "skipped"
(exit code 77) rather than failing.

## Where things live

| Area | Folder |
| --- | --- |
| Public API | `include/jui.h` (the only public header) |
| Layout, styles (JSS), scene and painter | `src/` |
| Win32 windows, controls, input, text and services | `platform/windows/` |
| GPU devices and presentation | `Juicer GPU Engine/` |
| Examples | `examples/` |
| Tests | `tests/` and `Juicer GPU Engine/tests/` |

Each folder has a short `README.md` that explains what it owns.

## Guidelines

- **Keep the API C-compatible.** New public calls go in `include/jui.h` with C
  linkage. C++ helpers can sit on top in the `jui` namespace.
- **Version your structs.** Public structs start with `size` and
  `abi_version`. Bump `JUI_ABI_VERSION` (or `JGE_ABI_VERSION`) for an
  incompatible change.
- **Never throw across the API.** Return a status code.
- **Stay bounded.** Queues, caches and recordings have fixed limits and
  report `JGE_LIMIT` instead of growing without limit.
- **Threads.** Windows, controls and devices belong to the thread that
  created them. Document any call that may run on another thread.
- **Add a test** for new behavior where you can, and update the matching doc
  in `docs/`.
- Code builds warning-clean at `/W4 /permissive-`.

## New platforms and backends

Only Windows with Direct3D 11 exists today. Platform-independent code belongs
in `src/`. A new OS host goes in `platform/<os>/`, next to `platform/windows/`.
A new GPU backend goes in `Juicer GPU Engine/backends/<api>/`, next to
`d3d11/`, behind the interface in `Juicer GPU Engine/src/core/Backend.h`.
Please open an issue to discuss the plan before starting a port. It is a large
change, and we'd like to agree on the seams first.

## Pull requests

1. Fork the repository and create a branch from `main`.
2. Keep each pull request to one change, with a clear description.
3. Make sure the build and `ctest` pass.
4. By submitting a pull request, you agree that your work is licensed under
   the [MIT License](LICENSE).
