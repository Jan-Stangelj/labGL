#include <filesystem>
#include <optional>
#include <vector>

#include "fastgltf/core.hpp"
#include "fastgltf/tools.hpp"
#include "gl/platform/init.hpp"
#include "gl/platform/window.hpp"
#include "gl/raii/buffer.hpp"
#include "gl/raii/sampler.hpp"
#include "gl/raii/shader.hpp"
#include "gl/raii/texture.hpp"
#include "gl/scene/debugCamera.hpp"
#include "gl/util/stopwatch.hpp"
#include "glm/ext.hpp"
#include "glm/glm.hpp"
#include "spdlog/spdlog.h"
#include "stb/stb_image.h"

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
struct model {
  std::vector<material> materials;
  std::vector<mesh> meshes;
  std::vector<node> nodes;
};
}  // namespace gl

namespace {
std::span<const std::byte> bufferBytes(const fastgltf::Buffer& buffer) {
  return std::visit(
      fastgltf::visitor{
          [](const fastgltf::sources::Array& a) { return std::span<const std::byte>(a.bytes.data(), a.bytes.size()); },
          [](const fastgltf::sources::ByteView& b) { return b.bytes; },
          [](const fastgltf::sources::Vector& v) { return std::span<const std::byte>(v.bytes.data(), v.bytes.size()); },
          [](const auto&) -> std::span<const std::byte> { return {}; }},
      buffer.data);
}

std::span<const std::byte> imageBytes(const fastgltf::Asset& asset, const fastgltf::Image& image) {
  return std::visit(
      fastgltf::visitor{
          [&](const fastgltf::sources::BufferView& s) -> std::span<const std::byte> {
            const auto& view = asset.bufferViews.at(s.bufferViewIndex);
            const auto bytes = bufferBytes(asset.buffers.at(view.bufferIndex));
            return bytes.subspan(view.byteOffset, view.byteLength);
          },
          [](const fastgltf::sources::Array& a) { return std::span<const std::byte>(a.bytes.data(), a.bytes.size()); },
          [](const fastgltf::sources::ByteView& b) { return b.bytes; },
          [](const fastgltf::sources::Vector& v) { return std::span<const std::byte>(v.bytes.data(), v.bytes.size()); },
          [](const auto&) -> std::span<const std::byte> { return {}; }},
      image.data);
}
}  // namespace

std::optional<gl::model> loadModel(const std::filesystem::path& path) {
  gl::model modelOut;

  fastgltf::Parser parser;

  // Memory mapping is faster but also consumes more memory, if not available fall back to standard path
#if FASTGLTF_HAS_MEMORY_MAPPED_FILE
  auto data = fastgltf::MappedGltfFile::FromPath(path);
#else
  auto data = fastgltf::GltfDataBuffer::FromPath(path);
#endif

  if (data.error() != fastgltf::Error::None) {
    SPDLOG_WARN("failed to read glTF file located at {}, aborting: {}", path.string(),
                fastgltf::getErrorMessage(data.error()));
    return std::nullopt;
  }

  auto asset = parser.loadGltf(data.get(), path.parent_path(),
                               fastgltf::Options::LoadExternalBuffers | fastgltf::Options::LoadExternalImages);
  if (asset.error() != fastgltf::Error::None) {
    SPDLOG_WARN("failed to parse glTF file located at {}, aborting: {}", path.string(),
                fastgltf::getErrorMessage(asset.error()));
    return std::nullopt;
  }

  fastgltf::Error validationError = fastgltf::validate(asset.get());
  if (validationError != fastgltf::Error::None) {
    SPDLOG_WARN("glTF file located at {} is not valid: {}", path.string(), fastgltf::getErrorMessage(validationError));
    return std::nullopt;
  }

  if (asset.get().scenes.empty()) {
    SPDLOG_WARN("glTF file located at {} contains no scenes, aborting", path.string());
    return std::nullopt;
  }
  const std::size_t sceneIndex = asset.get().defaultScene.value_or(0);
  if (sceneIndex >= asset.get().scenes.size()) {
    SPDLOG_WARN("the default scene index {} is invalid for glTF file located at {} containing {} scenes, aborting",
                sceneIndex, path.string(), asset.get().scenes.size());
    return std::nullopt;
  }

  // Iterate throuh all the materials in the model and load them
  modelOut.materials.reserve(asset.get().materials.size());
  for (const fastgltf::Material& material : asset.get().materials) {
    gl::material materialOut;

    materialOut.albedoFactor = glm::make_vec4(material.pbrData.baseColorFactor.data());

    materialOut.doubleSided = material.doubleSided;

    if (material.pbrData.baseColorTexture.has_value()) {
      const std::size_t textureIndex = material.pbrData.baseColorTexture.value().textureIndex;
      const fastgltf::Texture& gltfTexture = asset.get().textures.at(textureIndex);

      const auto bytes = imageBytes(*asset, asset.get().images.at(gltfTexture.imageIndex.value()));

      if (!bytes.empty()) {
        materialOut.albedoTexture.emplace();

        int width, height, channels;
        unsigned char* data = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(bytes.data()),
                                                    static_cast<int>(bytes.size()), &width, &height, &channels, 0);

        GLenum dataFormatLUT[] = {GL_RGBA, GL_R, GL_RG, GL_RGB, GL_RGBA};
        materialOut.albedoTexture.value().create(width, height, GL_SRGB8_ALPHA8, true);
        materialOut.albedoTexture.value().loadData(dataFormatLUT[channels], GL_UNSIGNED_BYTE, data);
	materialOut.albedoTexture.value().generateMipmaps();

        stbi_image_free(data);
      }
    }

    struct materialUniform {
      glm::vec4 albedo = glm::vec4(1.0f);
      std::uint32_t flags = 0;
      std::uint32_t pad[3] = {0, 0, 0};
    };
    materialUniform temp;
    temp.albedo = materialOut.albedoFactor;
    temp.flags = static_cast<std::uint32_t>(materialOut.albedoTexture.has_value());
    materialOut.materialUniform.create(sizeof(materialUniform), &temp);

    modelOut.materials.push_back(std::move(materialOut));
  }

  // Iterate throuh all the meshes in the model and load them
  modelOut.meshes.reserve(asset.get().meshes.size());
  for (const fastgltf::Mesh& mesh : asset->meshes) {
    gl::mesh meshOut;
    meshOut.primitives.reserve(mesh.primitives.size());

    for (const fastgltf::Primitive& primitive : mesh.primitives) {
      gl::primitive primitiveOut;

      // Ensure the primitive is rendered with the correct mode
      primitiveOut.type = static_cast<GLenum>(primitive.type);

      // Load the vertex positions
      auto position = primitive.findAttribute("POSITION");
      if (position == primitive.attributes.end()) continue;
      const fastgltf::Accessor& positionAccessor = asset.get().accessors.at(position->accessorIndex);
      std::vector<gl::vertex> vertices;
      vertices.reserve(positionAccessor.count);

      fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset.get(), positionAccessor, [&](fastgltf::math::fvec3 p) {
        vertices.push_back({{p.x(), p.y(), p.z()}, {0.0f, 0.0f}});
      });

      // And the UV's
      auto uv = primitive.findAttribute("TEXCOORD_0");
      if (uv != primitive.attributes.end()) {
        const fastgltf::Accessor& uvAccessor = asset.get().accessors.at(uv->accessorIndex);

        std::size_t uvIndex = 0;
        fastgltf::iterateAccessor<fastgltf::math::fvec2>(
            asset.get(), uvAccessor, [&](fastgltf::math::fvec2 t) { vertices.at(uvIndex++).uv = glm::vec2(t.x(), t.y()); });
      }

      // Try to get the mesh indices, if not present they are generated manually (0, 1, 2, 3, 4, 5, ...)
      std::vector<std::uint32_t> indices;
      if (primitive.indicesAccessor.has_value()) {
        const fastgltf::Accessor& indexAccessor = asset->accessors.at(primitive.indicesAccessor.value());

        indices.reserve(indexAccessor.count);
        fastgltf::iterateAccessor<std::uint32_t>(asset.get(), indexAccessor,
                                                 [&](std::uint32_t index) { indices.push_back(index); });
      } else {
        indices.reserve(vertices.size());
        for (std::uint32_t i = 0; i < vertices.size(); i++) indices.push_back(i);
      }

      primitiveOut.vertexBuffer.create(vertices.size() * sizeof(gl::vertex), vertices.data());
      primitiveOut.indexBuffer.create(indices.size() * sizeof(std::uint32_t), indices.data());
      primitiveOut.indexCount = indices.size();

      if (primitive.materialIndex.has_value()) primitiveOut.materialIndex = primitive.materialIndex.value();

      meshOut.primitives.push_back(std::move(primitiveOut));
    }

    modelOut.meshes.push_back(std::move(meshOut));
  }

  // Iterate throuh all the nodes in the default scene
  fastgltf::iterateSceneNodes(*asset, sceneIndex, fastgltf::math::fmat4x4(),
                              [&](fastgltf::Node& node, fastgltf::math::fmat4x4 nodeModelTransform) {
                                if (!node.meshIndex.has_value()) return;

                                gl::node nodeOut;

                                nodeOut.nodeModelTransform = glm::make_mat4(nodeModelTransform.data());

                                nodeOut.meshIndex = node.meshIndex.value();

                                modelOut.nodes.push_back(std::move(nodeOut));
                              });

  return modelOut;
}

int main(void) {
  gl::init(true);

  {
    gl::window window;
    window.create(1920, 1080, "labGL");
    glViewport(0, 0, window.getWidth(), window.getHeight());

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);

    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    gl::stopwatch modelLoadingTime;
    gl::model model = loadModel("assets/models/DamagedHelmet.glb").value();
    SPDLOG_INFO("loading {} meshes took {}s", model.meshes.size(), modelLoadingTime.get());

    gl::material nullMaterial;
    float data[8] = {1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    nullMaterial.materialUniform.create(sizeof(data), data);

    gl::sampler sampler;
    sampler.bind(0);

    glm::mat4 modelMatrix(1.0f);
    gl::buffer modelMatrixBuffer;
    modelMatrixBuffer.create(sizeof(glm::mat4), &modelMatrix);

    gl::debugCamera cam;

    gl::shader simpleShader;
    simpleShader.loadFromFile("assets/shaders/shader.vert", "assets/shaders/shader.frag");

    gl::stopwatch time;
    double deltaTime = 0.0;
    bool mouseCaptured = false;
    bool running = true;
    while (running) {
      deltaTime = time.get();
      time.reset();

      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) running = false;

        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT)
          mouseCaptured = window.captureMouse(true);
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT) {
          mouseCaptured = false;
          window.captureMouse(false);
        }
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
          mouseCaptured = false;
          window.captureMouse(false);
        }

        if (event.type == SDL_EVENT_MOUSE_MOTION && mouseCaptured)
          cam.updateDirection(event.motion.xrel, -event.motion.yrel);
      }

      if (mouseCaptured) cam.updateOrigin(deltaTime);
      cam.apply(0);

      glClearColor(0.2f, 0.3f, 0.3f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

      simpleShader.use();

      for (const gl::node& node : model.nodes) {
        glm::mat4 localTransform = modelMatrix * node.nodeModelTransform;
        modelMatrixBuffer.write(0, sizeof(glm::mat4), &localTransform);
        modelMatrixBuffer.bind(gl::bufferTarget::UNIFORM_BUFFER, 1);

        const gl::mesh& mesh = model.meshes.at(node.meshIndex);

        for (const gl::primitive& primitive : mesh.primitives) {
          if (primitive.materialIndex.has_value()) {
            const gl::material& material = model.materials.at(primitive.materialIndex.value());

            if (material.albedoTexture.has_value()) material.albedoTexture.value().bind(0);

            if (material.doubleSided)
              glDisable(GL_CULL_FACE);
            else
              glEnable(GL_CULL_FACE);

            material.materialUniform.bind(gl::bufferTarget::UNIFORM_BUFFER, 2);
          } else {
            glEnable(GL_CULL_FACE);
            nullMaterial.materialUniform.bind(gl::bufferTarget::UNIFORM_BUFFER, 2);
          }

          primitive.vertexBuffer.bind(gl::bufferTarget::SHADER_STORAGE_BUFFER, 0);
          primitive.indexBuffer.bind(gl::bufferTarget::SHADER_STORAGE_BUFFER, 1);
          glDrawArrays(primitive.type, 0, primitive.indexCount);
        }
      }

      window.swapBuffers();
    }
  }

  gl::quit();
  return 0;
}
