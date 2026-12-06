# Preferences in C++

`main.cpp` uses one `<jui.h>` include in a normal C++ class. The class owns
its settings and a writable UTF-8 profile name. Each checkbox changes a bool member, and the change handler
recalculates whether Restore defaults should be enabled. The renderer and
ABI are shared with the C calculator.

Pass an absolute `.jss` path as the first command-line argument to enable live
style edits. `preferences.jss` demonstrates root tokens, classes, focus, hover,
pressed/disabled colors and container layout. It is copied to the standalone
build for editing and installed with this example. Omitting the argument
uses the bundled sheet without a watcher.
