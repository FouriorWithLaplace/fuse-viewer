#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

out vec3 viewPosition;
out vec3 viewNormal;

void main() {
    mat4 modelView = view * model;
    vec4 point = modelView * vec4(position, 1.0);
    viewPosition = point.xyz;
    viewNormal = mat3(transpose(inverse(modelView))) * normal;
    gl_Position = projection * point;
}
