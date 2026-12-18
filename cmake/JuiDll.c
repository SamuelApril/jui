/* jui.dll: the whole of jui.lib behind a plain C interface, so any compiler
   (GCC, Clang, MSVC) and any language with a C FFI can call JUI. The exports
   come from JuiDllExports.cmake; this file only gives the DLL a source. */
#include <windows.h>
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)instance; (void)reason; (void)reserved;
    return TRUE;
}
