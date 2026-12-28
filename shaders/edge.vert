#version 450

layout(binding = 0) uniform UniformLocationObject {
    mat4 model;
    mat4 view;
    mat4 proj;
} ulo;

layout(location = 0) in vec3 inPosition; // tube of radius 1 along +Y, y in [0, 1]
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec4 inPosLength;
layout(location = 4) in vec4 inDirValue;
layout(location = 5) in vec4 inRadius;

layout(location = 0) out vec3 fragNormal;
layout(location = 1) out float fragValue;

void main() {
    vec3 dir = inDirValue.xyz;
    float len = inPosLength.w;
    if (len <= 0.0) { // hidden edge: outside of the clip volume
        gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
        fragNormal = vec3(0.0, 1.0, 0.0);
        fragValue = 0.0;
        return;
    }
    vec3 helper = abs(dir.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 tangent = normalize(cross(helper, dir));
    vec3 bitangent = cross(dir, tangent);
    float r = inRadius.x;
    vec3 world = inPosLength.xyz + dir * (inPosition.y * len)
               + r * (tangent * inPosition.x + bitangent * inPosition.z);
    gl_Position = ulo.proj * ulo.view * ulo.model * vec4(world, 1.0);
    fragNormal = mat3(ulo.model) * (tangent * inNormal.x + bitangent * inNormal.z);
    fragValue = inDirValue.w;
}
