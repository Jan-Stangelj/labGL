#version 460 core

layout(location = 0) in vec2 uvIn;

layout(location = 0) out vec4 colorOut;

layout(binding = 0) uniform sampler2D albedoTexture;

void main() {  
  vec3 color = pow(texture(albedoTexture, uvIn).rgb, vec3(1.0/2.2));
  colorOut = vec4(color.rgb, 1.0);
}
