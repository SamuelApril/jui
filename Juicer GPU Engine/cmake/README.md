# Shader build helpers

Targets that use HLSL can compile their shaders into DXBC headers with the
Windows SDK's FXC. The engine accepts shader bytes from its callers. Its
runtime has no shader compiler dependency.
