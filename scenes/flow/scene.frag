#include "shared/effects/pointer.glsl"
#include "shared/effects/flow.glsl"
#include "shared/effects/waves.glsl"

float scene(vec2 pixel) {
    float hover;
    float flow = flowField(displace(pixel, hover));
    float waves = waveSum(pixel);
    return param_brightness * (flow + 0.55*waves/(1.0+abs(waves)));
}
