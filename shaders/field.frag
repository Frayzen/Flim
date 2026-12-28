#version 450

layout(location = 0) in vec3 fragNormal;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) in float fragValue;
layout(location = 3) flat in float fragVisible;

layout(location = 0) out vec4 outColor;

layout(binding = 1) uniform FieldUniform {
    float vmin;
    float vmax;
    int colormap;
    int showEdges;
    int hasField;
} field;

vec3 viridis(float t) {
    const vec3 c0 = vec3(0.2777273272234177, 0.005407344544966578, 0.3340998053353061);
    const vec3 c1 = vec3(0.1050930431085774, 1.404613529898575, 1.384590162594685);
    const vec3 c2 = vec3(-0.3308618287255563, 0.214847559468213, 0.09509516302823659);
    const vec3 c3 = vec3(-4.634230498983486, -5.799100973351585, -19.33244095627987);
    const vec3 c4 = vec3(6.228269936347081, 14.17993336680509, 56.69055260068105);
    const vec3 c5 = vec3(4.776384997670288, -13.74514537774601, -65.35303263337234);
    const vec3 c6 = vec3(-5.435455855934631, 4.645852612178535, 26.3124352495832);
    return c0 + t * (c1 + t * (c2 + t * (c3 + t * (c4 + t * (c5 + t * c6)))));
}

vec3 blueWhiteRed(float t) {
    vec3 blue = vec3(0.23, 0.30, 0.75);
    vec3 white = vec3(0.87, 0.87, 0.87);
    vec3 red = vec3(0.71, 0.02, 0.15);
    return t < 0.5 ? mix(blue, white, t * 2.0) : mix(white, red, t * 2.0 - 1.0);
}

vec3 colorOf(float value) {
    if (field.hasField == 0)
        return vec3(0.6);
    float t = clamp((value - field.vmin) / max(field.vmax - field.vmin, 1e-30), 0.0, 1.0);
    if (field.colormap == 1)
        return blueWhiteRed(t);
    if (field.colormap == 2)
        return vec3(t);
    return viridis(t);
}

float shade(vec3 normal) {
    vec3 lightDirection = normalize(vec3(0.3, 0.8, 0.5));
    return 0.45 + 0.55 * abs(dot(normalize(normal), lightDirection));
}

void main() {
    if (fragVisible < 0.5)
        discard;
    vec3 color = colorOf(fragValue) * shade(fragNormal);
    if (field.showEdges != 0 && fragTexCoord.x >= 0.0) {
        // distance to the closest face edge, in pixels
        float d;
        if (fragTexCoord.x >= 1.5) { // quad, uv in [2, 3]
            vec2 uv = fragTexCoord - 2.0;
            vec2 q = min(uv, 1.0 - uv) / fwidth(uv);
            d = min(q.x, q.y);
        } else { // triangle, barycentric
            vec3 b = vec3(fragTexCoord, 1.0 - fragTexCoord.x - fragTexCoord.y);
            vec3 q = b / fwidth(b);
            d = min(q.x, min(q.y, q.z));
        }
        float edge = 1.0 - smoothstep(0.5, 1.5, d);
        color = mix(color, color * 0.35, edge);
    }
    outColor = vec4(color, 1.0);
}
