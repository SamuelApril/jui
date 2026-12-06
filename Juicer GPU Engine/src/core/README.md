# Core

Device metadata, reference ownership, descriptor checks and surface operations
share one small dispatch table per backend. A build with graphics disabled
still exports the C contract and reports unavailable backends. `Resources.cpp`
accounts for live vertex and texture payloads and validates upload bounds.
`Render.cpp` validates device ownership, vertex ranges and physical clips
before dispatching a render pass. `Completion.cpp` establishes query ownership
and delegates polling and submission to the backend.

`Composition.cpp` validates offscreen load operations and dispatches texture
passes. Draw validation is shared with surface rendering and rejects target
feedback before clearing. Renderable storage uses the existing texture budget.
