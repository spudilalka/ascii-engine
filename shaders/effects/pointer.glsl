vec2 displace(vec2 pixel, out float hover) {
    hover = 0.0;
    if (abs(cursor.w) <= 0.0001) return pixel;
    vec2 delta = pixel - cursor.xy;
    hover = abs(cursor.w) * exp(-dot(delta,delta)/(cursor.z*cursor.z));
    return pixel + hover * (cursor.w < 0.0 ? vec2(-delta.y,delta.x) : delta);
}
