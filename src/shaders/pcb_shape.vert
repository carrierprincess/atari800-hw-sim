// One board shape (track, pad, via, hole, line, arc) per instance, as KiCad 11 draws them: a quad
// just larger than the shape, whose edge the fragment shader works out exactly.
AIN(0) in vec2 a_corner;        // quad corner, -1..1
AIN(1) in vec4 i_place;         // x, y on the bench (mm); direction of the shape's own x axis
AIN(2) in vec4 i_par;           // a, b, c, kind (see pcb_art.h)
AIN(3) in vec4 i_color;
UBLOCK                          // u[0] = scale xy, offset xy (mm to clip); u[1].x = mm per pixel
VAR(0) out vec2 v_local;
VAR(1) out vec4 v_par;
VAR(2) out vec4 v_color;
VAR(3) out float v_px;

void main() {
    float px = u[1].x;
    if (i_color.a <= 0.0) {                 // not drawn: off screen, so it is neither binned nor shaded
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        v_local = vec2(0.0); v_par = vec4(0.0); v_color = vec4(0.0); v_px = px;
        return;
    }
    int kind = int(i_par.w + 0.5);
    float a = i_par.x, b = i_par.y;
    float thin = px * 0.5;                  // nothing is drawn thinner than a pixel
    vec2 ext;
    if (kind == 0)      { float hw = max(b, thin); ext = vec2(a + hw, hw); }
    else if (kind == 1) ext = vec2(max(a, thin));
    else if (kind >= 5) ext = vec2(a + max(b, thin));
    else                ext = vec2(max(a, thin), max(b, thin));
    ext += px * 0.75;
    vec2 l = a_corner * ext;
    vec2 w = i_place.xy + vec2(l.x * i_place.z - l.y * i_place.w, l.x * i_place.w + l.y * i_place.z);
    gl_Position = vec4(w * u[0].xy + u[0].zw, 0.5, 1.0);
    v_local = l; v_par = i_par; v_color = i_color; v_px = px;
}
