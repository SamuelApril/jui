# JSON

This portable service handles external UTF-8 JSON through the C API and C++
facade in `<jui.h>`. The reader validates one entire document and uses borrowed
token spans. It allocates no field tree or decoded strings. The writer keeps a
fixed container stack and streams counted bytes within the caller's limit.
The UTF-8 checker is shared by both directions.

[Reader and writer reference](../../../../../docs/jui/current-syntax.md#json-for-file-formats-and-protocols).
