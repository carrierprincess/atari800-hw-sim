// Filled areas (zone fills, polygons, the board inside its outline), already cut into triangles.
AIN(0) in vec2 a_pos;
UBLOCK                          // u[0] = scale xy, offset xy (mm to clip); u[2] = color
VAR(0) out vec4 v_color;

void main() {
    gl_Position = vec4(a_pos * u[0].xy + u[0].zw, 0.5, 1.0);
    v_color = u[2];
}
