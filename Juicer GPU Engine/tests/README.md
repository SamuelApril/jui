# Verification

`Contracts.c` compiles the SDK-independent public headers as C11 and checks
descriptor validation, unavailable backends and null handles. `Windows.cpp`
tests real D3D11 clear/present/resize on hardware and on WARP. It checks the
actual BGRA back buffers, owner-thread enforcement, zero-size suspension,
window reuse, device retention and error translation. The readback is confined
to the test. The device-removal case checks HRESULT translation.

`Drawing.cpp` verifies two overlapping, clipped, blended draws, R8 and BGRA8
uploads, limit and cross-device rejection, release of queued resources and
completion reuse. The Windows SDK compiles `Drawing.hlsl` before testing.
