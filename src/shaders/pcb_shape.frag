VAR(0) in vec2 v_local;
VAR(1) in vec4 v_par;
VAR(2) in vec4 v_color;
VAR(3) in float v_px;
FOUT(0) out vec4 o_color;

float sd_box(vec2 p, vec2 b) {
    vec2 d = abs(p) - b;
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}
float sd_round_box(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
float sd_capsule(vec2 p, float half_len, float radius) {
    p.x -= clamp(p.x, -half_len, half_len);
    return length(p) - radius;
}

void main() {
    int kind = int(v_par.w + 0.5);
    float a = v_par.x, b = v_par.y, c = v_par.z;
    float thin = v_px * 0.5;
    vec2 p = v_local;
    float d;
    if (kind == 0)      d = sd_capsule(p, a, max(b, thin));
    else if (kind == 1) d = length(p) - max(a, thin);
    else if (kind == 2) d = sd_box(p, vec2(a, b));
    else if (kind == 3) d = sd_round_box(p, vec2(a, b), min(c, min(a, b)));
    else if (kind == 4) d = a > b ? sd_capsule(p, a - b, b) : sd_capsule(p.yx, b - a, a);
    else if (kind == 5) d = abs(length(p) - a) - max(b, thin);
    else {
        // an arc of radius a spanning c either side of the local x axis
        vec2 q = vec2(p.x, abs(p.y));
        vec2 end = vec2(cos(c), sin(c));
        d = (end.x * q.y - end.y * q.x <= 0.0 ? abs(length(q) - a) : length(q - end * a)) - max(b, thin);
    }
    float aa = v_px * 0.5;                  // one pixel of transition, centered on the edge
    float alpha = 1.0 - smoothstep(-aa, aa, d);
    if (alpha < 0.004) discard;
    o_color = vec4(v_color.rgb, v_color.a * alpha);
}
