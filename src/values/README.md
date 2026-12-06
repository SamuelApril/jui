# Values

Portable value types read from text, declared in `<jui.h>`.
`VersionNumber.cpp` parses and orders dotted numeric versions
(`14.38.33130`, `18.2.0` from `v18.2.0` after the caller drops the `v`).
`ElapsedTimer` and `ScopedValue` are header-only in `<jui.h>`.

`Url.cpp` handles URI components, percent encoding and relative resolution
in portable C++.
