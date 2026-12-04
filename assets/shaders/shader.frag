#version 460 core

layout(location = 0) in vec2 uvIn;

layout(binding = 2, std140) uniform materialUniform {
  vec4 albedo;
  uint flags;
};

layout(binding = 0) uniform sampler2D albedoTexture;

layout(location = 0) out vec4 colorOut;

void main() {  
  vec3 color = albedo.rgb;
  if (flags == 1u) color *= texture(albedoTexture, uvIn).rgb;
  colorOut = vec4(pow(color.rgb, vec3(1.0/2.2)), 1.0);
}
