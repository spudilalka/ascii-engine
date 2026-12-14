// Fixed in grid space so dim water moves without temporally randomized grain.
int bayer2(ivec2 position) {
    return ((position.x ^ position.y) << 1) | position.y;
}

float ditherLowDensity(float level) {
    if (level <= 0.0) return 0.0;
    if (level >= max(lowDensityRamp.x, lowDensityRamp.z)) return level;

    ivec2 cell = ivec2(gl_FragCoord.xy);
    int rank = 4*bayer2(cell & 1) + bayer2((cell >> 1) & 1);
    float threshold = (float(rank) + 0.5) / 16.0;
    // Interpolate physical ink coverage, then select the corresponding lookup bin.
    if (level < lowDensityRamp.x)
        return level / lowDensityRamp.x > threshold ? lowDensityRamp.y : 0.0;
    float fraction = (level - lowDensityRamp.x) / (lowDensityRamp.z - lowDensityRamp.x);
    return fraction > threshold ? lowDensityRamp.w : lowDensityRamp.y;
}
