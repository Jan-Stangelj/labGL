#include "gl/scene/model.hpp"

#include "fastgltf/core.hpp"
#include "fastgltf/tools.hpp"
#include "gl/raii/buffer.hpp"
#include "glm/ext.hpp"
#include "glm/glm.hpp"
#include "spdlog/spdlog.h"
#include "stb/stb_image.h"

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

gl::model::model() {
  float data[8] = {1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
  m_nullMaterial.materialUniform.create(sizeof(data), data);

  m_modelMatrixBuffer.create(sizeof(glm::mat4) * 2);
}

gl::model::model(gl::model&& other) noexcept {
  if (!m_meshes.empty()) SPDLOG_TRACE("model move-assign discarded an existing model");

  m_nullMaterial = std::move(other.m_nullMaterial);
  float data[8] = {1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
  other.m_nullMaterial.materialUniform.create(sizeof(data), data);

  m_modelMatrixBuffer = std::move(other.m_modelMatrixBuffer);
  other.m_modelMatrixBuffer.create(sizeof(glm::mat4) * 2);

  m_materials = std::move(other.m_materials);
  m_meshes = std::move(other.m_meshes);
  m_nodes = std::move(other.m_nodes);
}

gl::model& gl::model::operator=(gl::model&& other) noexcept {
  if (this != &other) {
    if (!m_meshes.empty()) SPDLOG_TRACE("model move-assign discarded an existing model");
    m_materials = std::move(other.m_materials);
    m_meshes = std::move(other.m_meshes);
    m_nodes = std::move(other.m_nodes);
  }
  return *this;
}

bool gl::model::load(const std::filesystem::path& path) {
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
    return false;
  }

  auto asset = parser.loadGltf(data.get(), path.parent_path(),
                               fastgltf::Options::LoadExternalBuffers | fastgltf::Options::LoadExternalImages);
  if (asset.error() != fastgltf::Error::None) {
    SPDLOG_WARN("failed to parse glTF file located at {}, aborting: {}", path.string(),
                fastgltf::getErrorMessage(asset.error()));
    return false;
  }

  fastgltf::Error validationError = fastgltf::validate(asset.get());
  if (validationError != fastgltf::Error::None) {
    SPDLOG_WARN("glTF file located at {} is not valid: {}", path.string(), fastgltf::getErrorMessage(validationError));
    return false;
  }

  if (asset.get().scenes.empty()) {
    SPDLOG_WARN("glTF file located at {} contains no scenes, aborting", path.string());
    return false;
  }
  const std::size_t sceneIndex = asset.get().defaultScene.value_or(0);
  if (sceneIndex >= asset.get().scenes.size()) {
    SPDLOG_WARN("the default scene index {} is invalid for glTF file located at {} containing {} scenes, aborting",
                sceneIndex, path.string(), asset.get().scenes.size());
    return false;
  }

  // Iterate throuh all the materials in the model and load them
  m_materials.reserve(asset.get().materials.size());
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

    m_materials.push_back(std::move(materialOut));
  }

  // Iterate throuh all the meshes in the model and load them
  m_meshes.reserve(asset.get().meshes.size());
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

    m_meshes.push_back(std::move(meshOut));
  }

  // Iterate throuh all the nodes in the default scene
  fastgltf::iterateSceneNodes(*asset, sceneIndex, fastgltf::math::fmat4x4(),
                              [&](fastgltf::Node& node, fastgltf::math::fmat4x4 nodeModelTransform) {
                                if (!node.meshIndex.has_value()) return;

                                gl::node nodeOut;

                                nodeOut.nodeModelTransform = glm::make_mat4(nodeModelTransform.data());

                                nodeOut.meshIndex = node.meshIndex.value();

                                m_nodes.push_back(std::move(nodeOut));
                              });

  return true;
}

void gl::model::draw() const {
  glm::quat qx = glm::angleAxis(glm::radians(rotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
  glm::quat qy = glm::angleAxis(glm::radians(rotation.y), glm::vec3(0.0f, 1.0f, 0.0f));
  glm::quat qz = glm::angleAxis(glm::radians(rotation.z), glm::vec3(0.0f, 0.0f, 1.0f));
  glm::quat qRotation = qz * qy * qx;
  glm::mat4 modelMatrix =
      glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(qRotation) * glm::scale(glm::mat4(1.0f), scale);
  for (const gl::node& node : m_nodes) {
    glm::mat4 localTransform = modelMatrix * node.nodeModelTransform;
    m_modelMatrixBuffer.write(0, sizeof(glm::mat4), &localTransform);
    m_modelMatrixBuffer.bind(gl::bufferTarget::UNIFORM_BUFFER, 1);

    const gl::mesh& mesh = m_meshes.at(node.meshIndex);

    for (const gl::primitive& primitive : mesh.primitives) {
      if (primitive.materialIndex.has_value()) {
        const gl::material& material = m_materials.at(primitive.materialIndex.value());

        if (material.albedoTexture.has_value()) material.albedoTexture.value().bind(0);

        if (material.doubleSided)
          glDisable(GL_CULL_FACE);
        else
          glEnable(GL_CULL_FACE);

        material.materialUniform.bind(gl::bufferTarget::UNIFORM_BUFFER, 2);
      } else {
        glEnable(GL_CULL_FACE);
        m_nullMaterial.materialUniform.bind(gl::bufferTarget::UNIFORM_BUFFER, 2);
      }

      primitive.vertexBuffer.bind(gl::bufferTarget::SHADER_STORAGE_BUFFER, 0);
      primitive.indexBuffer.bind(gl::bufferTarget::SHADER_STORAGE_BUFFER, 1);
      glDrawArrays(primitive.type, 0, primitive.indexCount);
    }
  }
}
