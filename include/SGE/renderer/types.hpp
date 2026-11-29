#ifndef SGE_RENDERER_TYPES_HPP_
#define SGE_RENDERER_TYPES_HPP_

#include <array>

#include <LLGL/Constants.h>
#include <LLGL/FragmentAttribute.h>
#include <LLGL/LLGL.h>
#include <LLGL/PipelineLayout.h>
#include <LLGL/PipelineStateFlags.h>
#include <LLGL/ShaderFlags.h>
#include <LLGL/Utils/VertexFormat.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <SGE/assert.hpp>
#include <SGE/renderer/macros.hpp>
#include <SGE/renderer/material.hpp>
#include <SGE/renderer/mesh.hpp>
#include <SGE/renderer/resource.hpp>
#include <SGE/types/sampler.hpp>
#include <SGE/types/shader_def.hpp>
#include <SGE/utils/containers/dense_storage.hpp>

namespace sge {

struct Vertex {
    float x;
    float y;

    explicit Vertex(float x, float y) noexcept : x(x), y(y) {}
};

// #pragma pack(push, 1)

struct LineInstance {
    glm::vec2 start;
    glm::vec2 end;
    glm::vec4 borderRadius;
    float thickness;
    uint32_t colorPacked;
    uint32_t opacityFlags; // packed 16-bit opacity + flags
};

struct SpriteInstance {
    glm::quat rotation;
    glm::vec4 uvOffsetScale;
    glm::vec3 position;
    glm::vec2 size;
    glm::vec2 offset;
    float outlineThickness;
    uint32_t colorPacked;
    uint32_t outlineColorPacked;
    uint32_t opacities; // packed two 16-bit floats
    uint8_t flags;
};

struct NinePatchInstance {
    glm::quat rotation;
    glm::vec4 uvOffsetScale;
    glm::uvec4 margin;
    glm::vec2 position;
    glm::vec2 offset;
    glm::vec2 sourceSize;
    glm::vec2 outputSize;
    uint32_t colorPacked;
    uint32_t opacityFlags; // packed 16-bit opacity + flags
};

struct VectorShapeInstance {
    glm::vec2 pos;
    glm::vec2 worldSize;
    glm::vec2 shapeSize;
    float bandHeight;
    uint32_t partitionOffset;
    uint32_t partitionCount;
    uint32_t colorPacked;
    uint32_t opacityFlags; // packed 16-bit opacity + flags
};

struct GlyphInstanceSDF {
    glm::vec2 pos;
    glm::vec2 size;
    glm::vec2 textureSize;
    glm::vec2 uv;
    uint32_t colorPacked;
    uint32_t opacityFlags; // packed 16-bit opacity + flags
};

struct ShapeInstance {
    glm::vec4 borderRadius;
    glm::vec3 position;
    glm::vec2 size;
    glm::vec2 offset;
    float borderThickness;
    uint32_t colorPacked;
    uint32_t borderColorPacked;
    uint32_t opacities; // packed two 16-bit floats
    uint8_t shape;
    uint8_t flags;
};

// #pragma pack(pop)

using PipelineId = Handle<LLGL::PipelineState>;
using RenderPassId = Handle<LLGL::RenderPass>;
using RenderTargetId = Handle<LLGL::RenderTarget>;

struct GraphicsPipelineConfig {
    LLGL::BlendDescriptor blend;
    LLGL::StencilDescriptor stencil;
    std::string debugName;
    LLGL::DepthDescriptor depth;
    Ref<LLGL::PipelineLayout> layout;
    Ref<LLGL::Shader> vertexShader;
    Ref<LLGL::Shader> geometryShader;
    Ref<LLGL::Shader> pixelShader;
    std::vector<LLGL::VertexAttribute> inputVertexAttribs;
    std::vector<LLGL::VertexAttribute> outputVertexAttribs;
    RenderPassId renderPass;
    sge::PrimitiveTopology primitiveTopology = sge::PrimitiveTopology::TriangleList;
    sge::IndexFormat indexFormat = sge::IndexFormat::None;
    sge::CullMode cullMode = sge::CullMode::None;
    sge::FrontFace frontFace = sge::FrontFace::CCW;
    bool scissorTestEnabled = false;
};

struct ComputePipelineConfig {
    const char* debugName = nullptr;
    LLGL::PipelineLayout* pipelineLayout = nullptr;
    LLGL::Shader* computeShader = nullptr;
};

struct AttachmentConfig {
    AttachmentConfig() = default;
    explicit AttachmentConfig(const sge::Ref<LLGL::Texture>& t) :
        format(t->GetFormat()),
        texture(t)
    {}

    LLGL::Format format = LLGL::Format::Undefined;
    sge::Ref<LLGL::Texture> texture = nullptr;
    long bindFlags = (LLGL::BindFlags::Sampled | LLGL::BindFlags::ColorAttachment);
    uint32_t mipLevel = 0;
    uint32_t arrayLayer = 0;
};

struct RenderTargetConfig {
    std::string debugName;
    RenderPassId renderPass;
    LLGL::Extent2D resolution;
    LLGL::Format format;

    std::array<sge::AttachmentConfig, LLGL_MAX_NUM_COLOR_ATTACHMENTS> colorAttachments;
    sge::AttachmentConfig depthStencilAttachment;
};

struct RenderPassConfig {
    std::string debugName;
    std::array<LLGL::AttachmentFormatDescriptor, LLGL_MAX_NUM_COLOR_ATTACHMENTS> colorAttachments;
    LLGL::AttachmentFormatDescriptor depthAttachment;
    LLGL::AttachmentFormatDescriptor stencilAttachment;
};

struct TextureConfig {
    const char* debugName = nullptr;
    LLGL::TextureType textureType = LLGL::TextureType::Texture2D;
    LLGL::Extent3D extent = LLGL::Extent3D(1, 1, 1);
    sge::Ref<sge::Sampler> sampler;
    LLGL::Format format = LLGL::Format::RGBA8UNorm;
    uint32_t arrayLayers = 1;
    bool generateMipMaps = false;
};

struct FramebufferConfig {
    std::array<sge::AttachmentConfig, LLGL_MAX_NUM_COLOR_ATTACHMENTS> colorAttachments;
    sge::AttachmentConfig depthStencilAttachment;

    const char* debugName = nullptr;
    sge::Ref<LLGL::RenderPass> renderPass;
    LLGL::Extent2D resolution;
    uint8_t samples = 1;
};

struct ShaderConfig {
    LLGL::FragmentShaderAttributes fragment;
};

struct BloomSettings {
    float threshold = 1.f;
    float knee = 0.f;
    float intensity = 1.f;
    float scatter = 1.f;
    uint8_t maxIterations = 6;
};

inline constexpr bool operator==(const BloomSettings& a, const BloomSettings& b) noexcept {
    return a.threshold == b.threshold &&
           a.knee == b.knee &&
           a.intensity == b.intensity &&
           a.scatter == b.scatter &&
           a.maxIterations == b.maxIterations;
}

enum class Tonemapping : uint8_t {
    AcesFit = 0,
    Aces,
};

struct TonemapSettings {
    float exposure = 0.67f;
    Tonemapping method = Tonemapping::AcesFit;
};

inline constexpr bool operator==(const TonemapSettings& a, const TonemapSettings& b) noexcept {
    return a.exposure == b.exposure
        && a.method == b.method;
}

struct SpriteBatchPipeline {
    sge::PipelineId additive;
    sge::PipelineId alphaBlend;
    sge::PipelineId opaque;
    sge::PipelineId premultipliedAlpha;

    sge::PipelineId depthAdditive;
    sge::PipelineId depthAlphaBlend;
    sge::PipelineId depthOpaque;
    sge::PipelineId depthPremultipliedAlpha;
};

struct TextureWithSampler {
    LLGL::Texture* texture = nullptr;
    LLGL::Sampler* sampler = nullptr;
};

} // namespace sge

#endif