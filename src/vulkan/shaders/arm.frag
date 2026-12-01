#version 450
// The Vulkan twin of kArmFragment in src/render/hand_renderer.cpp.
layout(location = 0) in vec2 vUv;
layout(location = 1) in float vShade;
layout(location = 2) in float vDist;
layout(std140, set = 0, binding = 0) uniform Block {
    mat4 uProj;
    vec3 uLight;
    vec3 uFogColor;
    vec2 uFogRange;
    vec2 uEnvFog;
} u;
layout(set = 1, binding = 0) uniform sampler2D uSkin;
layout(location = 0) out vec4 frag;
void main() {
    vec4 c = texture(uSkin, vUv);
    if (c.a < 0.1) discard;
    frag = vec4(c.rgb * vShade * u.uLight, 1.0);
    float fog = max(clamp((vDist - u.uFogRange.x) / (u.uFogRange.y - u.uFogRange.x), 0.0, 1.0),
                    clamp((vDist - u.uEnvFog.x) / (u.uEnvFog.y - u.uEnvFog.x), 0.0, 1.0));
    frag = vec4(mix(frag.rgb, u.uFogColor, fog), frag.a);
}
