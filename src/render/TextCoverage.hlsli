// Adapted from Microsoft Terminal's dwrite_helpers.hlsl, MIT. The source
// notice is in licenses/Microsoft-Terminal-MIT.txt.
float correctedAlpha(float coverage, float intensity, float contrast, float4 gammaRatios) {
    const float adjusted = coverage * (contrast + 1) / (coverage * contrast + 1);
    return saturate(adjusted + adjusted * (1 - adjusted) * (
        (gammaRatios.x * intensity + gammaRatios.y) * adjusted + gammaRatios.z * intensity + gammaRatios.w));
}
