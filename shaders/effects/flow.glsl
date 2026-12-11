float flowField(vec2 pixel) {
    vec2 extent = gridSize * cellPixels;
    vec2 p = (pixel - 0.5 * extent) * scale / min(extent.x, extent.y);
    const float tau = 6.28318530718;
    float phase = 2.0 * p.y + 0.45 * sin(tau * (1.2 * p.x + 0.10 * t))
                + 0.30 * cos(tau * (p.x - p.y - 0.15 * t)) + 0.20 * t;
    return 0.5 + 0.5 * sin(tau * phase);
}
