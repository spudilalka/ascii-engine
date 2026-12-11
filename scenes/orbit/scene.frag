float scene(vec2 pixel) {
    vec2 extent = gridSize*cellPixels;
    vec2 p = (2.0*pixel-extent)/min(extent.x,extent.y);
    float r2 = dot(p,p);
    if (r2 >= 0.8) return 0.0;
    vec3 normal = normalize(vec3(p,sqrt(0.8-r2)));
    float spin = (param_reverse ? -1.0 : 1.0)*t*0.314159265;
    float bands = 0.82+0.18*cos(float(param_bands)*normal.y+spin);
    return max(0.0,dot(normal,normalize(vec3(cos(spin),-0.5,0.9))))*bands;
}
