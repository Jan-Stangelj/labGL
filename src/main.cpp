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

struct vertex {
  glm::vec3 position;
  glm::vec2 uv;
};

struct submesh {
  gl::buffer vertexBuffer;
  gl::buffer indexBuffer;
  std::uint32_t numIndices = 0;

  std::optional<gl::texture2d> albedo;
  std::optional<gl::sampler> sampler;

  glm::mat4 transform = glm::mat4(1.0f);
};



std::optional<std::vector<submesh>> loadModel(const std::filesystem::path& model) {
  std::vector<submesh> meshes;

  fastgltf::Parser parser;

  auto data = fastgltf::GltfDataBuffer::FromPath(model);
  if (data.error() != fastgltf::Error::None) {
    SPDLOG_WARN("failed to read glTF file located at {}, aborting", model.string());
    return std::nullopt;
  }

  auto asset = parser.loadGltf(data.get(), model.parent_path(), fastgltf::Options::LoadExternalBuffers | fastgltf::Options::LoadExternalImages);
  if (asset.error() != fastgltf::Error::None) {
    SPDLOG_WARN("failed to parse glTF file located at {}, aborting", model.string());
    return std::nullopt;
  }

  if (asset->scenes.empty()) {
    SPDLOG_WARN("{} glTF file contains no scenes, aborting", model.string());
    return std::nullopt;
  }
  const std::size_t sceneIndex = asset->defaultScene.value_or(0);
  if (sceneIndex >= asset->scenes.size()) {
    SPDLOG_WARN("default scene index is invalid for glTF file located at {}, aborting", model.string());
    return std::nullopt;
  }

  // Iterate throuh all the nodes in the default scene
  fastgltf::iterateSceneNodes(
      *asset, sceneIndex, fastgltf::math::fmat4x4(), [&](fastgltf::Node& node, fastgltf::math::fmat4x4 localTransform) {
        if (!node.meshIndex.has_value()) return;

        // Get the mesh in the node
        const fastgltf::Mesh& mesh = asset->meshes[*node.meshIndex];

        // Get the local transform of the node
        glm::mat4 glmTransform = glm::make_mat4(localTransform.data());

        // Iterate throuh all the primitives in teh mesh
        for (const fastgltf::Primitive& primitive : mesh.primitives) {
	  if (primitive.type != fastgltf::PrimitiveType::Triangles) {
	    SPDLOG_WARN("glTF mesh located at {} contains unsupported primitive type, skipping primitive", model.string());
	    continue;
	  }

          // Get the vertex position accessor
          auto position = primitive.findAttribute("POSITION");
          if (position == primitive.attributes.end()) continue;
          const fastgltf::Accessor& positionAccessor = asset->accessors[position->accessorIndex];

          submesh sm;
          sm.transform = glmTransform;

	  std::vector<vertex> vertices;
          vertices.reserve(positionAccessor.count);

          // Get the vertex position data
          fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset.get(), positionAccessor, [&](fastgltf::math::fvec3 p) {
            vertices.push_back({{p.x(), p.y(), p.z()}, {0.0f, 0.0f}});
          });

          // Load the UV's
          auto uv = primitive.findAttribute("TEXCOORD_0");
          if (uv != primitive.attributes.end()) {
            const fastgltf::Accessor& uvAccessor = asset->accessors[uv->accessorIndex];

            std::size_t uvIndex = 0;
            fastgltf::iterateAccessor<fastgltf::math::fvec2>(asset.get(), uvAccessor, [&](fastgltf::math::fvec2 t) {
              if (uvIndex < vertices.size()) vertices[uvIndex].uv = glm::vec2(t.x(), t.y());
              uvIndex++;
            });
          }

	  std::vector<std::uint32_t> indices;

          // Try to get the mesh indices, if not present they are generated manually (1, 2, 3, 4, 5, ...)
          if (primitive.indicesAccessor.has_value()) {
            const fastgltf::Accessor& indexAccessor = asset->accessors[*primitive.indicesAccessor];
            indices.reserve(indexAccessor.count);
	    sm.numIndices = indexAccessor.count;
            fastgltf::iterateAccessor<std::uint32_t>(asset.get(), indexAccessor,
                                                     [&](std::uint32_t index) { indices.push_back(index); });
          } else {
            indices.reserve(vertices.size());
	    sm.numIndices = vertices.size();
            for (std::uint32_t i = 0; i < vertices.size(); i++) indices.push_back(i);
          }

          // Finally upload the data to the gpu and append the submesh to the vector
          sm.vertexBuffer.create(vertices.size() * sizeof(vertex), vertices.data());
          sm.indexBuffer.create(indices.size() * sizeof(std::uint32_t), indices.data());

          meshes.push_back(std::move(sm));
        }
      });
  return meshes;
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
    std::vector<submesh> meshes = loadModel("assets/models/DamagedHelmet.glb").value();
    SPDLOG_INFO("loading {} submeshes took {}s", meshes.size(), modelLoadingTime.get());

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

      for (submesh& sm : meshes) {
	simpleShader.use();

        sm.vertexBuffer.bind(gl::bufferTarget::SHADER_STORAGE_BUFFER, 0);
        sm.indexBuffer.bind(gl::bufferTarget::SHADER_STORAGE_BUFFER, 1);

        glm::mat4 localTransform = sm.transform * modelMatrix;
        modelMatrixBuffer.write(0, sizeof(glm::mat4), &localTransform);
        modelMatrixBuffer.bind(gl::bufferTarget::UNIFORM_BUFFER, 1);

        glDrawArrays(GL_TRIANGLES, 0, sm.numIndices);
      }

      window.swapBuffers();
    }
  }

  gl::quit();
  return 0;
}
