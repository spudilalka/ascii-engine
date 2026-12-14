#include "shared/effects/pointer.glsl"
#include "shared/effects/flow.glsl"
#include "shared/effects/waves.glsl"
#include "shared/effects/low-density.glsl"

float scene(vec2 pixel) {
    float hover;
    float flow = flowField(displace(pixel, hover));
    float waves = abs(waveSum(pixel));
    float water = param_brightness * (0.035 + 0.026*flow + 0.15*abs(hover) + 1.45*waves/(1.0+waves));
    return ditherLowDensity(water);
}
