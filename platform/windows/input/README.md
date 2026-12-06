# Windows input and text transfer

`Input.cpp` decodes keys and window focus for the owner thread. `Pointer.cpp`
translates mouse and Windows pointer events into client pixels, including
fractional wheel detents and pen or touch pressure when reported. `Text.cpp`
handles committed characters, surrogate pairs, IMM composition and candidate
placement. `Clipboard.cpp` transfers counted Unicode text and Shell file lists.
File writes can compare the original sequence while the clipboard is open.
`Grapheme.cpp`
provides logical UTF-8 caret boundaries through Windows ICU.

`Port.cpp` attaches the decoder to an existing HWND using the Windows subclass
chain. It detaches on window destruction and keeps its state through nested
callbacks. A content port can own mouse capture and the text cursor while the
focused port supplies keyboard input and the IME caret rectangle.

The [public API](../../../include/jui.h) uses caller-owned input state and a
synchronous sink. The [window host](../host/README.md) routes events to the
focused, captured or hit-tested control. Its consumers own interactions and
request redraws. See the [desktop input contract](../../../../../../docs/jui/native-input.md)
for adoption, limits and evidence.

Grapheme.cpp exposes Unicode letter, number and mark categories for input
clients. Text consumers can trim a borrowed UTF-8 span through the public
JUI API. It returns the retained byte offset and length using Unicode
White_Space. ASCII uses direct classification. The first Unicode call loads
the Windows ICU functions used for classification and boundaries.
[Windows ICU](https://learn.microsoft.com/en-us/windows/win32/intl/international-components-for-unicode--icu-) ·
[ICU character properties](https://unicode-org.github.io/icu-docs/apidoc/released/icu4c/uchar_8h.html).

Logical key text is opt-in and borrows keyboard-layout UTF-8 until delivery returns. System IME composition and committed text still take their normal paths.
