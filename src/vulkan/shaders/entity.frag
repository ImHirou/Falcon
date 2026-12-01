#version 450
// The Vulkan twin of kFragment in src/render/entity_draw.hpp.
layout(location = 0) in vec2 vUv;
layout(location = 1) in float vShade;
layout(location = 2) in float vDist;
layout(std140, set = 0, binding = 0) uniform Block {
    mat4 uProj;
    vec3 uLight;
    vec3 uTint;
    float uHurt;
    vec3 uFogColor;
    vec2 uFogRange;
    vec2 uEnvFog;
} u;
layout(set = 1, binding = 0) uniform sampler2D uSkin;
layout(location = 0) out vec4 frag;
void main() {
    vec4 c = texture(uSkin, vUv);
    if (c.a < 0.1) discard;
    vec3 lit = c.rgb * u.uTint * vShade;
    lit = mix(vec3(1.0, 0.0, 0.0), lit, 1.0 - 0.3 * u.uHurt);
    float fog = 0.0;
    float span1 = u.uFogRange.y - u.uFogRange.x;
    float span2 = u.uEnvFog.y - u.uEnvFog.x;
    if (span1 > 0.0)
        fog = max(fog, clamp((vDist - u.uFogRange.x) / span1, 0.0, 1.0));
    if (span2 > 0.0)
        fog = max(fog, clamp((vDist - u.uEnvFog.x) / span2, 0.0, 1.0));
    frag = vec4(mix(lit * u.uLight, u.uFogColor, fog), 1.0);
}
