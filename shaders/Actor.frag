#version 330 core
in vec3 viewPosition;
in vec3 viewNormal;
layout(location = 0) out vec4 color;

uniform vec3 lightPosition;

void main() {
    vec3 normal = normalize(viewNormal);
    vec3 toLight = lightPosition - viewPosition;
    float distanceSquared = dot(toLight, toLight);
    vec3 light = toLight * inversesqrt(max(distanceSquared, 1e-6));
    float diffuse = max(dot(normal, light), 0.0);
    const vec3 toCamera = vec3(0.0, 0.0, 1.0);
    vec3 halfVector = normalize(light + toCamera);
    float specular = pow(max(dot(normal, halfVector), 0.0), 28.0) * step(0.001, diffuse);
    float attenuation = 1.0 / (1.0 + 0.035 * distanceSquared);
    vec3 surface = vec3(0.33, 0.71, 0.70);
    vec3 directLight = surface * (0.64 * diffuse) + 0.16 * specular;
    color = vec4(surface * 0.36 + attenuation * directLight, 1.0);
}
