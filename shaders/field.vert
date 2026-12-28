#version 450

layout(binding = 0) uniform UniformLocationObject {
    mat4 model;
    mat4 view;
    mat4 proj;
} ulo;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in mat4 inInstanceMat;
layout(location = 7) in vec2 inField; // value, visible

layout(location = 0) out vec3 fragNormal;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) out float fragValue;
layout(location = 3) flat out float fragVisible;

void main() {
    mat4 transform = ulo.model * inInstanceMat;
    gl_Position = ulo.proj * ulo.view * transform * vec4(inPosition, 1.0);
    fragNormal = mat3(transform) * inNormal;
    fragTexCoord = inTexCoord;
    fragValue = inField.x;
    fragVisible = inField.y;
}
