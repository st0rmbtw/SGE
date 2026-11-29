#include <filesystem>
#include <fstream>
#include <sstream>

#include <SGE/assert.hpp>
#include <SGE/defines.hpp>
#include <SGE/profile.hpp>
#include <SGE/renderer/context.hpp>
#include <SGE/renderer/framebuffer_pool.hpp>
#include <SGE/renderer/types.hpp>
#include <SGE/types/shader_source.hpp>
#include <SGE/types/vector_shape.hpp>
#include <SGE/utils/hash.hpp>

#include <LLGL/Constants.h>
#include <LLGL/Format.h>
#include <LLGL/Platform/NativeHandle.h>
#include <LLGL/ResourceFlags.h>
#include <LLGL/ShaderFlags.h>
#include <LLGL/TextureFlags.h>

#if SGE_IMGUI_ENABLED
    #include <imgui.h>
    #include <backends/imgui_impl_glfw.h>
    #include "imgui_renderer.hpp"
#endif

#include "utils.hpp"
#include "../vector/convert.hpp"

namespace fs = std::filesystem;

bool sge::RenderContext::Init(sge::RenderBackend backend, ImGuiConfig imguiConfig) {
    m_backend = backend;
    m_imgui_config = imguiConfig;

    LLGL::Report report;

    LLGL::RenderSystemDescriptor rendererDesc;
    rendererDesc.moduleName = backend.ToString();

    LLGL::RendererConfigurationOpenGL glConfig;
    if (backend.IsOpenGL()) {
        glConfig.contextProfile = LLGL::OpenGLContextProfile::CoreProfile;

        rendererDesc.rendererConfig = &glConfig;
        rendererDesc.rendererConfigSize = sizeof(glConfig);
    }

#if SGE_DEBUG_LAYER_ENABLED
    m_debugger = new LLGL::RenderingDebugger();
    #if SGE_DEBUG
    rendererDesc.flags    = LLGL::RenderSystemFlags::DebugDevice;
    #endif
    rendererDesc.debugger = m_debugger;
#endif

    m_context = LLGL::RenderSystem::Load(rendererDesc, &report);

    if (report.HasErrors()) {
        SGE_LOG_ERROR("An error occured while loading render system: {}", report.GetText());
        return false;
    }

    if (m_context == nullptr) {
        SGE_LOG_ERROR("Couldn't load render system");
        return false;
    }

    LLGL::CommandBufferDescriptor command_buffer_desc;
    command_buffer_desc.numNativeBuffers = 3;
    m_command_buffer = m_context->CreateCommandBuffer(command_buffer_desc);

    LLGL::SamplerDescriptor desc;
    desc.minFilter = LLGL::SamplerFilter::Linear;
    desc.magFilter = LLGL::SamplerFilter::Linear;
    desc.mipMapFilter = LLGL::SamplerFilter::Linear;
    desc.addressModeU = LLGL::SamplerAddressMode::Clamp;
    desc.addressModeV = LLGL::SamplerAddressMode::Clamp;
    desc.addressModeW = LLGL::SamplerAddressMode::Clamp;
    m_linear_sampler = CreateSampler(desc);

    desc.minFilter = LLGL::SamplerFilter::Nearest;
    desc.magFilter = LLGL::SamplerFilter::Nearest;
    desc.mipMapFilter = LLGL::SamplerFilter::Nearest;
    m_nearest_sampler = CreateSampler(desc);

    const LLGL::RendererInfo& info = GetRendererInfo();

    SGE_LOG_INFO("{:<20} {}", "Renderer:", info.rendererName.c_str());
    SGE_LOG_INFO("{:<20} {}", "Device:", info.deviceName.c_str());
    SGE_LOG_INFO("{:<20} {}", "Vendor:", info.vendorName.c_str());
    SGE_LOG_INFO("{:<20} {}", "Shading Language:", info.shadingLanguageName.c_str());
    if (m_debugger != nullptr) {
        SGE_LOG_INFO("{:<20} Enabled", "Debug Layer:");
    } else {
        SGE_LOG_INFO("{:<20} Disabled", "Debug Layer:");
    }

    SGE_LOG_INFO("Extensions:");
    for (const auto& extension : info.extensionNames) {
        SGE_LOG_INFO("  {}", extension.c_str());
    }

    return true;
}

void sge::RenderContext::Destroy() {
    m_context->GetCommandQueue()->WaitIdle();

    ReleaseQueued();

#if SGE_IMGUI_ENABLED
    for (auto& [key, imguiContext] : m_imgui_context_map) {
        ImGui::SetCurrentContext(imguiContext);
        ImGuiRenderer::Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext(imguiContext);
    }
#endif

    for (auto& [key, swapChain] : m_swapchain_map) {
        Release(*swapChain);
    }

    for (auto& [key, renderPass] : m_render_passes) {
        Release(*renderPass);
    }

    for (auto& [key, renderTarget] : m_render_targets) {
        Release(*renderTarget.ptr);
    }

    for (auto& [key, pipelineState] : m_pipeline_states) {
        Release(*pipelineState);
    }

    m_pipeline_configs.clear();
    m_render_target_configs.clear();
    m_render_pass_configs.clear();
}

sge::RenderContext::~RenderContext() {
    if (m_context != nullptr) {
        m_context->GetCommandQueue()->WaitIdle();
    }

#if SGE_DEBUG_LAYER_ENABLED
    if (m_debugger != nullptr) {
        delete m_debugger;
    }
#endif

    if (m_context != nullptr) {
        m_context->Release(*m_command_buffer);
        LLGL::RenderSystem::Unload(std::move(m_context));
    }
}

LLGL::PipelineCache* sge::RenderContext::ReadPipelineCache(const std::filesystem::path& dir, const std::string& name, bool& hasInitialCache) {
    // Try to read PSO cache from file
    const std::string cacheFilename = name + '.' + std::string(m_backend.ToString()) + ".cache";
    const fs::path cachePath = dir / cacheFilename;

    LLGL::Blob pipelineCacheBlob = LLGL::Blob::CreateFromFile(cachePath.string());
    if (pipelineCacheBlob) {
        hasInitialCache = true;
    }

    return m_context->CreatePipelineCache(pipelineCacheBlob);
}

void sge::RenderContext::SavePipelineCache(const std::filesystem::path& dir, const std::string& name, LLGL::PipelineCache& pipelineCache) {
    if (LLGL::Blob psoCache = pipelineCache.GetBlob())
    {
        const std::string cacheFilename = name + '.' + std::string(m_backend.ToString()) + ".cache";
        const fs::path cachePath = dir / cacheFilename;

        // Store PSO cache to file
        std::ofstream file{ cachePath, std::ios::out | std::ios::binary };
        file.write(
            reinterpret_cast<const char*>(psoCache.GetData()),
            static_cast<std::streamsize>(psoCache.GetSize())
        );
    }
}

void sge::RenderContext::UnregisterWindow(const GlfwWindow& window) {
    auto it = m_swapchain_map.find(window.GetID());
    if (it == m_swapchain_map.end())
        return;

    if (m_context != nullptr) {
        m_context->GetCommandQueue()->WaitIdle();
        Release(*it->second);
    }

    m_swapchain_map.erase(window.GetID());

#if SGE_IMGUI_ENABLED
    ReleaseImGuiContext(window);
#endif
}

LLGL::SwapChain& sge::RenderContext::GetOrCreateSwapChain(const std::shared_ptr<GlfwWindow>& window) {
    ZoneScoped;

    LLGL::SwapChain* swap_chain = nullptr;

    auto it = m_swapchain_map.find(window->GetID());

    if (it == m_swapchain_map.end()) {
        LLGL::SwapChainDescriptor swapChainDesc;
        swapChainDesc.resolution = window->GetContentSize();
        swapChainDesc.fullscreen = window->IsFullscreen();
        swapChainDesc.samples = window->GetSamples();
        // swapChainDesc.colorBits = settings.transparent ? 32 : 24;

        swap_chain = m_context->CreateSwapChain(swapChainDesc, window);
        SGE_ASSERT(swap_chain != nullptr);

        swap_chain->SetVsyncInterval(window->GetVsyncInterval());

        m_swapchain_map.try_emplace(window->GetID(), swap_chain);
    } else {
        swap_chain = it->second;
    }

    return *swap_chain;
}

LLGL::SwapChain* sge::RenderContext::GetSwapChain(const GlfwWindow& window) {
    auto it = m_swapchain_map.find(window.GetID());
    if (it == m_swapchain_map.end()) {
        return nullptr;
    }
    return it->second;
}

void sge::RenderContext::Present(const sge::GlfwWindow& window) {
    ZoneScoped;

    auto it = m_swapchain_map.find(window.GetID());
    SGE_ASSERT(it != m_swapchain_map.end());

    it->second->Present();
}

LLGL::PipelineState& sge::RenderContext::GetOrCreatePipeline(sge::PipelineId id) {
    ZoneScoped;

    SGE_ASSERT(GetCurrentTarget() != nullptr);
    SGE_ASSERT(m_pipeline_configs.contains(id));

    const GraphicsPipelineConfig& config = m_pipeline_configs.get(id);

    LLGL::PipelineState* pipeline = nullptr;

    const auto key = internal::PipelineConfigKey{ .render_target=GetCurrentTarget(), .config_id=id };
    const auto it_pipeline = m_pipeline_states.find(key);
    if (it_pipeline != m_pipeline_states.end()) {
        pipeline = it_pipeline->second;
    } else {
        const LLGL::RenderPass* renderPass = GetCurrentTarget()->GetRenderPass();
        if (config.renderPass.IsValid()) {
            renderPass = &GetOrCreateRenderPass(config.renderPass, GetCurrentTarget()->GetSamples());
        }

        LLGL::GraphicsPipelineDescriptor pipelineDesc;
        pipelineDesc.depth = config.depth;
        pipelineDesc.blend = config.blend;
        pipelineDesc.debugName = config.debugName.c_str();
        pipelineDesc.pipelineLayout = config.layout.Get();
        pipelineDesc.inputVertexAttribs = config.inputVertexAttribs;
        pipelineDesc.outputVertexAttribs = config.outputVertexAttribs;
        pipelineDesc.vertexShader = config.vertexShader.Get();
        pipelineDesc.geometryShader = config.geometryShader.Get();
        pipelineDesc.fragmentShader = config.pixelShader.Get();
        pipelineDesc.primitiveTopology = ConvertTopologyToLLGL(config.primitiveTopology);
        pipelineDesc.indexFormat = ConvertIndexFormatToLLGL(config.indexFormat);
        pipelineDesc.renderPass = renderPass;
        pipelineDesc.rasterizer.cullMode = ConvertCullModeFormatToLLGL(config.cullMode);
        pipelineDesc.rasterizer.frontCCW = config.frontFace == sge::FrontFace::CCW;
        pipelineDesc.rasterizer.scissorTestEnabled = config.scissorTestEnabled;
        pipelineDesc.rasterizer.multiSampleEnabled = (GetCurrentTarget()->GetSamples() > 1);

        pipeline = CreatePipelineState(pipelineDesc);
        SGE_ASSERT(pipeline != nullptr);

        m_pipeline_states[key] = pipeline;
    }

    return *pipeline;
}

LLGL::RenderTarget& sge::RenderContext::GetOrCreateRenderTarget(sge::RenderTargetId id, uint8_t samples) {
    ZoneScoped;

    SGE_ASSERT(m_render_target_configs.contains(id));

    const RenderTargetConfig& config = m_render_target_configs.get(id);

    LLGL::RenderTarget* renderTarget = nullptr;

    const auto key = internal::RenderTargetKey{
        .resolution=config.resolution,
        .config_id=id,
        .render_pass_id=config.renderPass,
        .format=config.format,
        .samples=samples,
    };

    const auto it_target = m_render_targets.find(key);
    if (it_target != m_render_targets.end()) {
        renderTarget = it_target->second.ptr;
    } else {
        CachedRenderTarget cachedRenderTarget;

        LLGL::RenderPass* renderPass = nullptr;
        if (config.renderPass.IsValid()) {
            renderPass = &GetOrCreateRenderPass(config.renderPass, samples);
        }

        LLGL::RenderTargetDescriptor targetDesc;
        targetDesc.resolution = config.resolution;
        targetDesc.samples = samples;
        targetDesc.renderPass = renderPass;

        if (samples > 1) {
            for (uint8_t i = 0; i < LLGL_MAX_NUM_COLOR_ATTACHMENTS; ++i) {
                targetDesc.resolveAttachments[i].format = config.colorAttachments[i].format;
                targetDesc.resolveAttachments[i].texture = config.colorAttachments[i].texture;
                targetDesc.resolveAttachments[i].mipLevel = config.colorAttachments[i].mipLevel;
                targetDesc.resolveAttachments[i].arrayLayer = config.colorAttachments[i].arrayLayer;
            }

            LLGL::TextureDescriptor textureDesc;
            textureDesc.type = LLGL::TextureType::Texture2DMS;
            textureDesc.extent.width = config.resolution.width;
            textureDesc.extent.height = config.resolution.height;
            textureDesc.miscFlags = LLGL::MiscFlags::FixedSamples;
            textureDesc.cpuAccessFlags = 0;
            textureDesc.samples = samples;

            for (uint8_t i = 0; i < LLGL_MAX_NUM_COLOR_ATTACHMENTS; ++i) {
                LLGL::Format attachmentFormat = config.colorAttachments[i].format;
                LLGL::Texture* attachmentTexture = config.colorAttachments[i].texture;

                if (attachmentFormat == LLGL::Format::Undefined && attachmentTexture != nullptr) {
                    attachmentFormat = attachmentTexture->GetFormat();
                }

                if (attachmentFormat != LLGL::Format::Undefined) {
                    textureDesc.format = attachmentFormat;
                    LLGL::Texture* texture = CreateTexture(textureDesc);
                    targetDesc.colorAttachments[i].texture = texture;
                    cachedRenderTarget.colorAttachmentTextures[i] = texture;
                }
            }
        } else {
            for (uint8_t i = 0; i < LLGL_MAX_NUM_COLOR_ATTACHMENTS; ++i) {
                targetDesc.colorAttachments[i].format = config.colorAttachments[i].format;
                targetDesc.colorAttachments[i].texture = config.colorAttachments[i].texture;
                targetDesc.colorAttachments[i].mipLevel = config.colorAttachments[i].mipLevel;
                targetDesc.colorAttachments[i].arrayLayer = config.colorAttachments[i].arrayLayer;
            }
        }

        targetDesc.depthStencilAttachment.format = config.depthStencilAttachment.format;
        targetDesc.depthStencilAttachment.texture = config.depthStencilAttachment.texture;
        targetDesc.depthStencilAttachment.mipLevel = config.depthStencilAttachment.mipLevel;
        targetDesc.depthStencilAttachment.arrayLayer = config.depthStencilAttachment.arrayLayer;

        renderTarget = CreateRenderTarget(targetDesc);
        cachedRenderTarget.ptr = renderTarget;

        m_render_targets.try_emplace(key, cachedRenderTarget);
    }

    return *renderTarget;
}

LLGL::RenderPass& sge::RenderContext::GetOrCreateRenderPass(sge::RenderPassId id, uint8_t samples) {
    ZoneScoped;

    SGE_ASSERT(m_render_pass_configs.contains(id));

    const RenderPassConfig& config = m_render_pass_configs.get(id);

    LLGL::RenderPass* renderPass = nullptr;

    const auto key = internal::RenderPassKey{
        .config_id=id,
        .samples=samples,
    };

    const auto it_target = m_render_passes.find(key);
    if (it_target != m_render_passes.end()) {
        renderPass = it_target->second;
    } else {
        LLGL::RenderPassDescriptor targetDesc;
        targetDesc.depthAttachment = config.depthAttachment;
        targetDesc.stencilAttachment = config.stencilAttachment;
        targetDesc.samples = samples;

        for (uint8_t i = 0; i < LLGL_MAX_NUM_COLOR_ATTACHMENTS; ++i) {
            targetDesc.colorAttachments[i] = config.colorAttachments[i];
        }

        renderPass = CreateRenderPass(targetDesc);
        m_render_passes.try_emplace(key, renderPass);
    }

    return *renderPass;
}

#if SGE_IMGUI_ENABLED

ImGuiContext* sge::RenderContext::GetImGuiContext(GlfwWindow& window) {
    auto it = m_imgui_context_map.find(window.GetID());
    if (it == m_imgui_context_map.end())
        return nullptr;
    return it->second;
}

ImGuiContext* sge::RenderContext::GetOrCreateImGuiContext(GlfwWindow& window) {
    ZoneScoped;

    ImGuiContext* context = GetImGuiContext(window);
    if (!context) {
        context = ImGui::CreateContext();
        {
            ImGuiIO& io = ImGui::GetIO();
            io.ConfigFlags = m_imgui_config.ConfigFlags;
            io.ConfigNavSwapGamepadButtons = m_imgui_config.ConfigNavSwapGamepadButtons;
            io.ConfigNavMoveSetMousePos = m_imgui_config.ConfigNavMoveSetMousePos;
            io.ConfigNavCaptureKeyboard = m_imgui_config.ConfigNavCaptureKeyboard;
            io.ConfigNavEscapeClearFocusItem = m_imgui_config.ConfigNavEscapeClearFocusItem;
            io.ConfigNavEscapeClearFocusWindow = m_imgui_config.ConfigNavEscapeClearFocusWindow;
            io.ConfigNavCursorVisibleAuto = m_imgui_config.ConfigNavCursorVisibleAuto;
            io.ConfigNavCursorVisibleAlways = m_imgui_config.ConfigNavCursorVisibleAlways;
            io.ConfigDockingNoSplit = m_imgui_config.ConfigDockingNoSplit;
            io.ConfigDockingNoDockingOver = m_imgui_config.ConfigDockingNoDockingOver;
            io.ConfigDockingWithShift = m_imgui_config.ConfigDockingWithShift;
            io.ConfigDockingAlwaysTabBar = m_imgui_config.ConfigDockingAlwaysTabBar;
            io.ConfigDockingTransparentPayload = m_imgui_config.ConfigDockingTransparentPayload;
            io.ConfigViewportsNoAutoMerge = m_imgui_config.ConfigViewportsNoAutoMerge;
            io.ConfigViewportsNoTaskBarIcon = m_imgui_config.ConfigViewportsNoTaskBarIcon;
            io.ConfigViewportsNoDecoration = m_imgui_config.ConfigViewportsNoDecoration;
            io.ConfigViewportsNoDefaultParent = m_imgui_config.ConfigViewportsNoDefaultParent;
            io.ConfigViewportsPlatformFocusSetsImGuiFocus = m_imgui_config.ConfigViewportsPlatformFocusSetsImGuiFocus;
        }
        ImGui::SetCurrentContext(context);
        ImGui::StyleColorsDark();

        LLGL::NativeHandle nativeHandle;
        window.GetNativeHandle(&nativeHandle, sizeof(nativeHandle));

        ImGui_ImplGlfw_InitForOther(window.GetGlfwHandle(), false);
        ImGuiRenderer::Init(shared_from_this());

        m_imgui_context_map.try_emplace(window.GetID(), context);
    }

    return context;
}

void sge::RenderContext::ReleaseImGuiContext(const GlfwWindow& window) {
    auto it = m_imgui_context_map.find(window.GetID());
    if (it == m_imgui_context_map.end()) {
        return;
    }

    ImGui::SetCurrentContext(it->second);

    ImGuiRenderer::Shutdown();
    ImGui_ImplGlfw_Shutdown();

    ImGui::DestroyContext(it->second);

    m_imgui_context_map.erase(it);
}

void sge::RenderContext::BeginImGuiFrame(GlfwWindow& window) {
    ZoneScoped;

    ImGui::SetCurrentContext(GetOrCreateImGuiContext(window));
    ImGui_ImplGlfw_NewFrame();
    ImGuiRenderer::NewFrame();
}

#endif

void sge::RenderContext::DeletePipeline(sge::PipelineId id) {
    if (!id.IsValid()) return;

    for (auto it = m_pipeline_states.begin(); it != m_pipeline_states.end();) {
        internal::PipelineConfigKey key = it->first;
        LLGL::PipelineState* value = it->second;

        if (key.config_id == id) {
            Release(*value);
            it = m_pipeline_states.erase(it);
            continue;
        }

        ++it;
    }

    m_pipeline_configs.remove(id);
}

void sge::RenderContext::DeleteRenderTarget(sge::RenderTargetId id) {
    if (!id.IsValid()) return;

    for (auto it = m_render_targets.begin(); it != m_render_targets.end();) {
        auto key = it->first;

        if (key.config_id == id) {
            it = m_render_targets.erase(it);
            continue;
        }

        ++it;
    }

    m_render_target_configs.remove(id);
}

sge::Raw<sge::Sampler> sge::RenderContext::CreateSampler(const LLGL::SamplerDescriptor& descriptor) {
    LLGL::Sampler* sampler = m_context->CreateSampler(descriptor);
    SGE_ASSERT(sampler != nullptr);
    return Raw<sge::Sampler>::Create(new Sampler(CreateUnique(sampler), descriptor));
}

sge::Texture sge::RenderContext::CreateTexture(const sge::TextureConfig& config, const LLGL::ImageView* initialData) {
    ZoneScoped;

    LLGL::TextureDescriptor texture_desc;
    texture_desc.debugName = config.debugName;
    texture_desc.type = config.textureType;
    texture_desc.extent = config.extent;
    texture_desc.arrayLayers = config.arrayLayers;
    texture_desc.bindFlags = LLGL::BindFlags::Sampled | LLGL::BindFlags::ColorAttachment;
    texture_desc.cpuAccessFlags = 0;
    texture_desc.mipLevels = config.generateMipMaps ? 0 : 1;
    texture_desc.miscFlags = LLGL::MiscFlags::FixedSamples;
    texture_desc.miscFlags |= LLGL::MiscFlags::GenerateMips * config.generateMipMaps;

    if (initialData == nullptr) {
        texture_desc.miscFlags |= LLGL::MiscFlags::NoInitialData;
    }

    LLGL::Texture* texture = CreateTexture(texture_desc, initialData);
    SGE_ASSERT(texture != nullptr);

    return sge::Texture(IdGenerator::Next(), sge::Size(config.extent.width, config.extent.height), config.sampler, Ref<LLGL::Texture>::Create(shared_from_this(), texture));
}

sge::Raw<LLGL::PipelineState> sge::RenderContext::CreatePipelineState(const LLGL::GraphicsPipelineDescriptor& desc) {
    LLGL::PipelineState* pipelineState = m_context->CreatePipelineState(desc);
    if (const LLGL::Report* report = pipelineState->GetReport()) {
        if (*report->GetText() != '\0') {
            if (report->HasErrors()) {
                SGE_DEBUG_BREAK();
                SGE_LOG_ERROR("Failed to create a pipeline. Error: {}", report->GetText());
                return Raw<LLGL::PipelineState>::Create(shared_from_this(), nullptr);
            }

            SGE_LOG_INFO("{}", report->GetText());
        }
    }
    return Raw<LLGL::PipelineState>::Create(shared_from_this(), pipelineState);
}

sge::Framebuffer sge::RenderContext::CreateFramebuffer(const sge::FramebufferConfig& config) {
    const auto maxTextureExtent = GetRenderingCaps().limits.max2DTextureSize;

    auto resolution = config.resolution;
    resolution.width = std::min(resolution.width, maxTextureExtent);
    resolution.height = std::min(resolution.height, maxTextureExtent);

    LLGL::RenderTargetDescriptor targetDesc;
    targetDesc.debugName = config.debugName;
    targetDesc.resolution = resolution;
    targetDesc.renderPass = config.renderPass;
    targetDesc.samples = config.samples;

    std::array<sge::Ref<LLGL::Texture>, LLGL_MAX_NUM_COLOR_ATTACHMENTS> textures;
    std::array<sge::Ref<LLGL::Texture>, LLGL_MAX_NUM_COLOR_ATTACHMENTS> msTextures;

    LLGL::TextureDescriptor textureDesc;
    textureDesc.type = LLGL::TextureType::Texture2D;
    textureDesc.extent.width = resolution.width;
    textureDesc.extent.height = resolution.height;
    textureDesc.mipLevels = 1;

    if (config.samples > 1) {
        LLGL::TextureDescriptor resolveTextureDesc = textureDesc;

        textureDesc.type = LLGL::TextureType::Texture2DMS;
        textureDesc.samples = config.samples;

        for (uint8_t i = 0; i < LLGL_MAX_NUM_COLOR_ATTACHMENTS; ++i) {
            const sge::AttachmentConfig& attachment = config.colorAttachments[i];

            sge::Ref<LLGL::Texture> resolveTexture = attachment.texture;
            if (!resolveTexture && attachment.format != LLGL::Format::Undefined) {
                resolveTextureDesc.format = attachment.format;
                resolveTextureDesc.bindFlags = attachment.bindFlags;
                resolveTexture = CreateTexture(resolveTextureDesc);
            }

            if (resolveTexture.IsValid()) {
                textureDesc.format = attachment.format;
                sge::Ref<LLGL::Texture> msTexture = CreateTexture(textureDesc);

                targetDesc.colorAttachments[i].format = attachment.format;
                targetDesc.colorAttachments[i].texture = msTexture;
                msTextures[i] = msTexture;
            }

            targetDesc.resolveAttachments[i].format = attachment.format;
            targetDesc.resolveAttachments[i].texture = resolveTexture;
            targetDesc.resolveAttachments[i].mipLevel = attachment.mipLevel;
            targetDesc.resolveAttachments[i].arrayLayer = attachment.arrayLayer;
            textures[i] = resolveTexture;
        }
    } else {
        for (uint8_t i = 0; i < LLGL_MAX_NUM_COLOR_ATTACHMENTS; ++i) {
            const sge::AttachmentConfig& attachment = config.colorAttachments[i];

            sge::Ref<LLGL::Texture> texture = attachment.texture;
            if (!texture && attachment.format != LLGL::Format::Undefined) {
                textureDesc.format = attachment.format;
                textureDesc.bindFlags = attachment.bindFlags;
                texture = CreateTexture(textureDesc);
            }

            targetDesc.colorAttachments[i].format = attachment.format;
            targetDesc.colorAttachments[i].texture = texture;
            targetDesc.colorAttachments[i].mipLevel = attachment.mipLevel;
            targetDesc.colorAttachments[i].arrayLayer = attachment.arrayLayer;

            textures[i] = texture;
        }
    }

    sge::Ref<LLGL::Texture> depthStencilTexture;
    if (config.depthStencilAttachment.format != LLGL::Format::Undefined) {
        textureDesc.format = config.depthStencilAttachment.format;
        textureDesc.bindFlags = config.depthStencilAttachment.bindFlags;
        textureDesc.samples = config.samples;
        depthStencilTexture = CreateTexture(textureDesc);
    }

    targetDesc.depthStencilAttachment.texture = depthStencilTexture;

    return sge::Framebuffer(CreateRenderTarget(targetDesc), textures, msTextures, depthStencilTexture, config.renderPass);
}

sge::TemporaryFramebuffer sge::RenderContext::GetTemporaryFramebuffer(LLGL::Extent2D resolution, const TemporaryFramebufferOptions& desc) {
#if SGE_DEBUG
    if (resolution.width == 0 || resolution.height == 0) {
        SGE_LOG_ERROR("Requested temporary framebuffer resolution is invalid! Width and height must be greater than zero.");
        return sge::TemporaryFramebuffer();
    }
#endif

    const auto maxTextureExtent = GetRenderingCaps().limits.max2DTextureSize;
    resolution.width = std::min(resolution.width, maxTextureExtent);
    resolution.height = std::min(resolution.height, maxTextureExtent);

    auto key = internal::TemporaryFramebufferKey {
        .bindFlags = desc.bindFlags,
        .format = desc.colorFormat,
        .depthFormat = desc.depthFormat,
        .samples = desc.samples
    };

    auto fb = m_temp_framebuffer_pool.Get(resolution, key);

    if (!fb.IsValid()) {
        sge::FramebufferConfig framebufferConfig;
        framebufferConfig.colorAttachments[0].format = desc.colorFormat;
        framebufferConfig.colorAttachments[0].bindFlags = desc.bindFlags;
        if (desc.depthFormat != LLGL::Format::Undefined) {
            framebufferConfig.depthStencilAttachment.format = desc.depthFormat;
            framebufferConfig.depthStencilAttachment.bindFlags = LLGL::BindFlags::Sampled | LLGL::BindFlags::DepthStencilAttachment;
        }
        framebufferConfig.resolution = resolution;
        framebufferConfig.samples = desc.samples;
        fb = m_temp_framebuffer_pool.Add(key, resolution, CreateFramebuffer(framebufferConfig));
        SGE_ASSERT(fb.IsValid());
    }

    return fb;
}

std::shared_ptr<sge::GpuVectorShape> sge::RenderContext::CreateVectorShape(const VectorShapeDesc& shapeDesc) {
    GpuVectorShapeDesc gpuDesc;

    std::vector<sge::vector::Curve> totalCurves;
    std::vector<sge::vector::Partition> totalPartitions;

    sge::vector::BuildOptions buildOpts{
        .tolerance = shapeDesc.tolerance,
        .curvesPerBand = shapeDesc.curvesPerBand,
        .maxBands = shapeDesc.maxBands,
        .flipY = shapeDesc.flipY
    };

    for (const auto& layer : shapeDesc.layers) {
        size_t partitionOffset = totalPartitions.size();

        sge::vector::ShapeData sd = sge::vector::BuildFromPath(layer.path, buildOpts);
        const glm::vec2 layerSize = layer.customSize.value_or(sd.size);
        gpuDesc.size = glm::max(gpuDesc.size, sd.origin + layerSize);
        gpuDesc.layers.push_back(GpuVectorShapeLayer {
            .color = layer.color.as_vec4(),
            .size = layerSize,
            .origin = sd.origin,
            .partitionOffset = static_cast<uint32_t>(partitionOffset),
            .partitionCount = static_cast<uint32_t>(sd.partitions.size()),
            .bandHeight = sd.bandHeight,
        });

        size_t curveOffset = totalCurves.size();
        for (auto& p : sd.partitions) {
            p.curveOffset += curveOffset;
        }

        totalCurves.append_range(sd.curves);
        totalPartitions.append_range(sd.partitions);
    }

    gpuDesc.curvesBuffer     = CreateStructuredBuffer<sge::vector::Curve>(totalCurves.size(), totalCurves.data());
    gpuDesc.partitionsBuffer = CreateStructuredBuffer<sge::vector::Partition>(totalPartitions.size(), totalPartitions.data());

    return std::make_shared<sge::GpuVectorShape>(std::move(gpuDesc));
}

sge::Ref<LLGL::Shader> sge::RenderContext::LoadShaderFromFile(const ShaderPath& shaderPath, const std::vector<ShaderDef>& shaderDefs, const sge::ShaderConfig& config) {
    ZoneScoped;

    const RenderBackend backend = m_backend;
    const ShaderType shaderType = shaderPath.shader_type;
    const char* entryPoint = shaderType.IsCompute() ? shaderPath.func_name.c_str() : shaderType.EntryPoint(backend);

    std::string filename = shaderType.IsCompute() ? shaderPath.func_name : shaderPath.name;
    if (backend.IsVulkan() || backend.IsOpenGL()) {
        filename += '.';
        filename += shaderType.Stage();
    }

    filename += shaderType.FileExtension(backend);

    const fs::path path = fs::path(backend.AssetFolder()) / filename;
    const std::string path_str = path.string().c_str();

    if (!fs::exists(path)) {
        SGE_LOG_ERROR("Failed to find shader '{}'", path_str.c_str());
        return sge::Raw<LLGL::Shader>::Create(shared_from_this(), nullptr);
    }

    std::vector<uint8_t> sourceData;
    LLGL::ShaderSourceType sourceType = LLGL::ShaderSourceType::CodeString;

    if (backend.IsVulkan()) {
        std::ifstream shaderFile(path, std::ios::binary);
        auto sourceDataSize = fs::file_size(path);
        shaderFile.read(reinterpret_cast<char*>(sourceData.data()), sourceDataSize);
        sourceType = LLGL::ShaderSourceType::BinaryBuffer;
    } else {
        std::ifstream shaderFile(path);
        std::stringstream buffer;
        buffer << shaderFile.rdbuf();

        std::string shaderSource = buffer.str();
        for (const ShaderDef& shader_def : shaderDefs) {
            size_t pos = 0;
            while ((pos = shaderSource.find(shader_def.name, pos)) != std::string::npos) {
                shaderSource.replace(pos, shader_def.name.length(), shader_def.value);
                pos += shader_def.value.length();
            }
        }

        sourceData = std::vector<uint8_t>(shaderSource.c_str(), shaderSource.c_str() + shaderSource.size() + 1);
    }

    sge::ShaderSource shaderSource;
    shaderSource.data = std::as_bytes(std::span(sourceData));
    shaderSource.type = sourceType;
    auto shader = CreateShader(shaderPath.shader_type, entryPoint, shaderSource, config);

    if (!shader) {
        std::println(stderr, "Shader file: {}", path_str);
    }
    return shader;
}

sge::Ref<LLGL::Shader> sge::RenderContext::CreateShader(sge::ShaderType shaderType, const char* entryPoint, sge::ShaderSource source, const sge::ShaderConfig& config) {
    SGE_ASSERT_M(source.data.data() != nullptr, "Data must not be null!");
    SGE_ASSERT_M(source.data.size() > 0, "Data size must be greater than zero!");

    auto sourceHash = sge::HASH_INIT;
    sge::hash_fnv1a(sourceHash, source.data);

    internal::ShaderKey key{ .sourceHash = sourceHash };
    auto it = m_shaders.find(key);
    if (it != m_shaders.end()) {
        return it->second;
    }

    const RenderBackend backend = m_backend;

    LLGL::ShaderDescriptor shaderDesc;
    shaderDesc.type = shaderType.ToLLGLType();
    shaderDesc.source = reinterpret_cast<const char*>(source.data.data());
    shaderDesc.sourceSize = source.data.size();
    shaderDesc.sourceType = source.type;

    if (!backend.IsVulkan() && !backend.IsOpenGL()) {
        shaderDesc.entryPoint = entryPoint;
        shaderDesc.profile = shaderType.Profile(backend);
    }

    shaderDesc.fragment = config.fragment;

    if (backend.IsOpenGL() && shaderType.IsFragment()) {
        shaderDesc.fragment.outputAttribs = {
            { "fragColor", LLGL::Format::RGBA8UNorm, 0, LLGL::SystemValue::Color }
        };
    }

#if SGE_DEBUG
    shaderDesc.flags |= LLGL::ShaderCompileFlags::NoOptimization;
#else
    shaderDesc.flags |= LLGL::ShaderCompileFlags::OptimizationLevel3;
#endif

    LLGL::Shader* shader = m_context->CreateShader(shaderDesc);
    if (const LLGL::Report* report = shader->GetReport()) {
        if (*report->GetText() != '\0') {
            if (report->HasErrors()) {
                SGE_DEBUG_BREAK();
                SGE_LOG_ERROR("Failed to create a shader. Error: {}", report->GetText());
                return sge::Raw<LLGL::Shader>::Create(shared_from_this(), nullptr);
            }

            SGE_LOG_INFO("{}", report->GetText());
        }
    }

    auto shaderRef = CreateRef(shader);
    m_shaders.emplace(key, shaderRef);
    return shaderRef;
}

void sge::RenderContext::ReleaseUntyped(LLGL::RenderSystemChild& resource) {
    if (auto* r = LLGL::CastTo<LLGL::Buffer>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::BufferArray>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::Texture>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::Sampler>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::Shader>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::PipelineLayout>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::PipelineState>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::RenderPass>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::ResourceHeap>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::PipelineCache>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::QueryHeap>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::Fence>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::SwapChain>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::RenderTarget>(&resource)) {
        m_context->Release(*r);
    }
    else if (auto* r = LLGL::CastTo<LLGL::CommandBuffer>(&resource)) {
        m_context->Release(*r);
    }
    else {
        SGE_UNREACHABLE();
    }
}

#if SGE_DEBUG_LAYER_ENABLED
void sge::RenderContext::GetFrameProfile(LLGL::FrameProfile* profile) {
    m_debugger->FlushProfile(profile);
}
#endif
