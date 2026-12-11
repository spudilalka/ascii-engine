float waveSum(vec2 pixel) {
    float sum = 0.0;
    for (int i=0; i<count; ++i) {
        vec4 impulse = impulses[i];
        bool shock = impulse.w < 0.0;
        float offset = length(pixel-impulse.xy) - impulse.z*waveParams.x*(shock ? 1.6 : 1.0);
        float u = offset / (waveParams.z*(shock ? 0.55 : 1.0));
        if (abs(u) < 3.5) {
            float carrier = cos(6.28318530718*offset/(waveParams.y*(shock ? 1.45 : 1.0)));
            sum += abs(impulse.w)*carrier*exp(-u*u);
        }
    }
    return sum;
}
