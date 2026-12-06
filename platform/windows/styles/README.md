# Win32 stylesheet integration

`Styles` applies owner-thread JSS publication to the current view and chooses
paint or layout invalidation. `StyleWatch` reads and parses the file on a
cancellable worker, then publishes via a bounded mailbox. The watcher is
created when the application opts into file styles. Platform-independent parsing
and cascade rules live in [src/style](../../../src/style/README.md).
