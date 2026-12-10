#pragma once

#include <optional>

#include "gl/raii/buffer.hpp"
#include "gl/raii/texture.hpp"
#include "glm/glm.hpp"

namespace gl {
struct vertex {
  glm::vec3 position = glm::vec3(0.0f);
  glm::vec2 uv = glm::vec2(0.0f);
};
struct material {
  std::optional<gl::texture2d> albedoTexture = std::nullopt;

  glm::vec4 albedoFactor = glm::vec4(1.0f);

  bool doubleSided = false;

  gl::buffer materialUniform;
};
struct primitive {
  gl::buffer vertexBuffer;
  gl::buffer indexBuffer;

  std::uint32_t indexCount = 0;

  std::optional<std::uint32_t> materialIndex = std::nullopt;

  GLenum type = GL_TRIANGLES;
};
struct mesh {
  std::vector<primitive> primitives;
};
struct node {
  std::uint32_t meshIndex = 0;
  glm::mat4 nodeModelTransform = glm::mat4(1.0f);
};

class model {
 public:
  model() = default;
  ~model() = default;

  model(const model&) = delete;
  model& operator=(model& other) noexcept = delete;

  model(model&& other) noexcept;
  model& operator=(model&& other) noexcept;

  bool load();
  void draw();

 private:
  std::vector<material> materials;
  std::vector<mesh> meshes;
  std::vector<node> nodes;
};
}  // namespace gl
