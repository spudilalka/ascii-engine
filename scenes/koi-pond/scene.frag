#include "shared/effects/flow.glsl"
#include "shared/effects/waves.glsl"
#include "shared/effects/low-density.glsl"
#include "fish.glsl"

float scene(vec2 pixel) {
    vec2 world = (pixel - agentView.xy) / agentView.z;
    float water = param_water_intensity *
        (0.025 + 0.024*flowField(pixel));
    float waves = abs(waveSum(pixel));
    water += param_ripple_strength * 1.2*waves/(1.0+waves);
    float wakes = 0.0;
    float fish = 0.0;
    for (int i=0; i<agentCount; ++i) {
        vec4 pose = agentPose[i];
        vec2 delta = world-pose.xy;
        float size = param_fish_size*agentStyle[i].y;
        float reach = (param_wake_strength>0.0 ? 3.05 : 1.85)*size;
        if (dot(delta,delta)>reach*reach) continue;
        vec2 along = pose.zw;
        vec2 p = vec2(dot(delta,along),dot(delta,vec2(-along.y,along.x)))/size;
        if (p.x < -1.10 && p.x > -3.0 && abs(p.y)<0.90 && param_wake_strength>0.0)
            wakes += koiWake(p,agentStyle[i]);
        if (p.x > -1.75 && p.x < 1.05 && abs(p.y)<0.88)
            fish = max(fish,koi(p,agentStyle[i]));
    }
    return max(fish,ditherLowDensity(water+param_wake_strength*wakes/(1.0+wakes)));
}
