#version 450

layout(location = 0) in vec3 fragNormal;
layout(location = 1) in vec2 fragUV;
layout(location = 2) in vec3 fragPos;

layout(location = 0) out vec4 outColor;

void main() {
    // Simple directional light (Phase 3 - will be replaced by full PBR later)
    vec3 lightDir = normalize(vec3(0.5, 1.0, 0.3));
    vec3 normal = normalize(fragNormal);
    float diff = max(dot(normal, lightDir), 0.15);
    vec3 color = vec3(0.7, 0.75, 0.8) * diff;
    outColor = vec4(color, 1.0);
}
