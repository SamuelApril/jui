"""JUI from Python, with nothing but the standard library (ctypes).

Put jui.dll next to this file (from the SDK's bin folder), then:
    python hello.py
"""
import ctypes
import os

jui = ctypes.CDLL(os.path.join(os.path.dirname(os.path.abspath(__file__)), "jui.dll"))
text = ctypes.c_char_p
jui.jui_window.argtypes = [text]
jui.jui_window.restype = ctypes.c_bool
jui.jui_title.argtypes = [text, text]
jui.jui_text.argtypes = [text, text]
jui.jui_button.argtypes = [text, text]
jui.jui_button.restype = ctypes.c_bool
jui.jui_input.argtypes = [text, ctypes.c_char_p, ctypes.c_size_t, text]
jui.jui_input.restype = ctypes.c_bool
jui.jui_row_begin.argtypes = [text]

name = ctypes.create_string_buffer(64)  # JUI edits this buffer in place.
count = 0

while jui.jui_window(b"Hello from Python"):
    jui.jui_title(b"Counter", None)
    jui.jui_input(b"Your name", name, len(name), None)
    who = name.value.decode("utf-8") or "you"
    jui.jui_text(f"{who} clicked {count} times.".encode(), None)

    jui.jui_row_begin(None)
    if jui.jui_button(b"Add one", b"primary"):
        count += 1
    if jui.jui_button(b"Reset", None):
        count = 0
    jui.jui_end()
