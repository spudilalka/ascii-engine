float ellipse(vec2 p, vec2 radii) {
    vec2 d = p/radii;
    return 1.0 - smoothstep(0.78,1.10,dot(d,d));
}

float koi(vec2 p, vec4 style) {
    float phase = style.x;
    float seed = style.z;
    float sway = smoothstep(0.15,1.62,-p.x);
    p.y -= 0.32*sway*sin(phase + 2.1*p.x);
    float taper = mix(0.31,0.52,smoothstep(-0.90,0.16,p.x));
    float body = ellipse(vec2(p.x-0.08,p.y),vec2(0.91,taper));
    float shoulder = ellipse(vec2(p.x-0.29,p.y),vec2(0.36,0.34));
    body = max(body,0.78*shoulder);

    // Paired swept pectoral fins and smaller pelvic fins.
    float side = abs(p.y);
    float fin = ellipse(vec2(p.x-0.23+0.72*(side-0.40),side-0.48),vec2(0.24,0.33));
    float pelvic = ellipse(vec2(p.x+0.48+0.50*(side-0.24),side-0.29),vec2(0.20,0.19));

    // A narrow peduncle and two flared lobes form the forked tail.
    float stem = ellipse(vec2(p.x+0.84,p.y),vec2(0.34,0.12));
    float fork = ellipse(vec2(p.x+1.31,side-0.19-0.48*(-p.x-1.10)),vec2(0.37,0.125));
    float fins = max(max(0.55*fin,0.43*pelvic),max(0.59*stem,0.60*fork));

    float marking = ellipse(p-vec2(-0.46+0.58*seed,0.13),vec2(0.32,0.26));
    marking = max(marking,ellipse(p-vec2(0.51-0.13*seed,-0.12),vec2(0.24,0.23)));
    float shine = ellipse(p-vec2(0.23,-0.12),vec2(0.60,0.17));
    float eye = ellipse(vec2(p.x-0.66,side-0.24),vec2(0.061,0.068));
    return max(fins, body*(0.79+0.14*shine-(0.24+0.23*seed)*marking-0.50*eye));
}

float koiWake(vec2 p,vec4 style) {
    float distance = -p.x-1.10;
    float arms = abs(abs(p.y)-0.29*distance);
    float falloff = smoothstep(0.0,0.36,distance)*(1.0-smoothstep(0.6,1.90,distance));
    float cadence = 0.55+0.45*cos(11.0*distance-style.x);
    return falloff*cadence*exp(-19.0*arms*arms)*min(1.2,style.w*9.0);
}
