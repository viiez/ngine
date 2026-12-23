module;

#include "vk.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <utility>

module ngine.rhi.vulkan;

import ngine.core;
import ngine.rhi;
import :common;
import :context;
import :resources;

namespace ngine::rhi::vulkan {

namespace {

// Muster für neuen Speicher (DeviceContext::poison_memory): als Adresse ungültig, als Index weit
// jenseits jedes Puffers, als f32 rund −8e18.
constexpr int poison_byte = 0xDE;

// Bittet um Speicher, den die CPU füllen kann, wenn auch der GPU-Speicher ein Muster bekommt.
void request_poison(const DeviceContext& context, VmaAllocationCreateInfo& info) {
    if (context.poison_gpu_memory) {
        info.flags |= static_cast<VmaAllocationCreateFlags>(
            VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    }
}

void poison(const DeviceContext& context, VmaAllocation allocation,
            const VmaAllocationInfo& allocated) {
    if (!context.poison_memory || allocated.pMappedData == nullptr) {
        return;
    }
    std::memset(allocated.pMappedData, poison_byte, static_cast<usize>(allocated.size));
    check(vmaFlushAllocation(context.allocator, allocation, 0, VK_WHOLE_SIZE),
          "vmaFlushAllocation");
}

} // namespace

Result<VkImageView> create_view(VkDevice device, VkImage image, VkFormat format,
                                VkImageAspectFlags aspect, u32 mip_levels, bool volume) {
    const VkImageViewCreateInfo view_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image,
        .viewType = volume ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = {aspect, 0, mip_levels, 0, 1},
    };
    VkImageView view = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateImageView(device, &view_info, nullptr, &view);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vkCreateImageView", result));
    }
    return view;
}

Result<std::unique_ptr<Texture>> create_texture(DeviceContext& context, const TextureDesc& desc) {
    const VkFormat format = to_vk(desc.format);
    if (format == VK_FORMAT_UNDEFINED || desc.extent.width == 0 || desc.extent.height == 0) {
        return std::unexpected("Ungültige Textur-Beschreibung");
    }
    const bool depth = is_depth(desc.format);
    if (desc.mip_levels == 0 || desc.mip_levels > full_mip_count(desc.extent)) {
        return std::unexpected("Ungültige Zahl von Mip-Stufen");
    }
    const bool mipmapped = desc.mip_levels > 1;
    // 3D-Texturen (R6.4): nur zum Lesen und Schreiben in Shadern, eine Stufe, kein Upload.
    const bool volume = desc.depth > 0;
    if (volume && (mipmapped || depth || is_compressed(desc.format) ||
                   has(desc.usage, TextureUsage::RenderTarget) ||
                   has(desc.usage, TextureUsage::TransferDst))) {
        return std::unexpected("3D-Texturen nur mit einer Stufe, zum Lesen und als Storage");
    }
    if (mipmapped &&
        (has(desc.usage, TextureUsage::RenderTarget) || has(desc.usage, TextureUsage::Storage))) {
        return std::unexpected("Mip-Stufen nur für Texturen ohne RenderTarget und Storage");
    }

    VkImageUsageFlags usage = 0;
    if (has(desc.usage, TextureUsage::RenderTarget)) {
        usage |= depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                       : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if (has(desc.usage, TextureUsage::Sampled)) {
        usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if (has(desc.usage, TextureUsage::Storage)) {
        // sRGB- und Tiefenformate können GPUs meist nicht als Storage-Bild schreiben.
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(context.physical_device, format, &properties);
        if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) == 0) {
            return std::unexpected("Das Format taugt auf dieser GPU nicht als Storage-Textur");
        }
        usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if (has(desc.usage, TextureUsage::TransferSrc)) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if (has(desc.usage, TextureUsage::TransferDst)) {
        usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    if (usage == 0) {
        return std::unexpected("Textur ohne Verwendung");
    }
    if (is_compressed(desc.format) &&
        (has(desc.usage, TextureUsage::RenderTarget) || has(desc.usage, TextureUsage::Storage))) {
        return std::unexpected("Blockkomprimierte Texturen nur zum Lesen");
    }
    if (mipmapped && !is_compressed(desc.format)) {
        // upload() rechnet die Stufen per Blit von Stufe zu Stufe. Blockkomprimierte Texturen
        // bekommen alle Stufen über upload_async().
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(context.physical_device, format, &properties);
        constexpr VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_BLIT_SRC_BIT |
                                                VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                                VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((properties.optimalTilingFeatures & needed) != needed) {
            return std::unexpected("Für dieses Format kann die GPU keine Mip-Stufen erzeugen");
        }
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    // Texturen zum Hochladen gehören mit Transfer-Queue beiden Familien (TD-17).
    VkSharingMode image_sharing = VK_SHARING_MODE_EXCLUSIVE;
    u32 image_family_count = 0;
    const u32* image_families = nullptr;
    if (has(desc.usage, TextureUsage::TransferDst)) {
        context.shared_with_transfer(image_sharing, image_family_count, image_families);
    }
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {desc.extent.width, desc.extent.height, volume ? desc.depth : 1u},
        .mipLevels = desc.mip_levels,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = image_sharing,
        .queueFamilyIndexCount = image_family_count,
        .pQueueFamilyIndices = image_families,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VmaAllocationCreateInfo allocation_info{.usage = VMA_MEMORY_USAGE_AUTO};
    request_poison(context, allocation_info);
    VulkanTexture::Parts parts;
    VmaAllocationInfo allocated{};
    if (const VkResult result = vmaCreateImage(context.allocator, &image_info, &allocation_info,
                                               &parts.image, &parts.allocation, &allocated);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vmaCreateImage", result));
    }
    poison(context, parts.allocation, allocated);

    auto view = create_view(context.device, parts.image, format,
                            depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,
                            desc.mip_levels, volume);
    if (!view) {
        vmaDestroyImage(context.allocator, parts.image, parts.allocation);
        return std::unexpected(std::move(view).error());
    }
    parts.view = *view;

    const auto fail = [&](std::string message) -> Result<std::unique_ptr<Texture>> {
        context.bindless.release(BindlessKind::SampledImage, parts.sampled_index);
        vkDestroyImageView(context.device, parts.view, nullptr);
        vmaDestroyImage(context.allocator, parts.image, parts.allocation);
        return std::unexpected(std::move(message));
    };
    if (has(desc.usage, TextureUsage::Sampled)) {
        parts.sampled_index = context.bindless.allocate(BindlessKind::SampledImage);
        if (parts.sampled_index == invalid_index) {
            return fail("Kein freier Platz für Texturen im bindlosen Satz");
        }
        context.bindless.write_image(BindlessKind::SampledImage, parts.sampled_index, parts.view);
    }
    if (has(desc.usage, TextureUsage::Storage)) {
        parts.storage_index = context.bindless.allocate(BindlessKind::StorageImage);
        if (parts.storage_index == invalid_index) {
            return fail("Kein freier Platz für Storage-Texturen im bindlosen Satz");
        }
        context.bindless.write_image(BindlessKind::StorageImage, parts.storage_index, parts.view);
    }
    return std::make_unique<VulkanTexture>(context, desc, parts);
}

void VulkanBuffer::write(u64 offset, std::span<const std::byte> data) {
    verify(desc_.memory == MemoryUsage::CpuWrite,
           "write() nur für Puffer mit MemoryUsage::CpuWrite, sonst Device::upload()");
    verify(offset <= desc_.size && data.size() <= desc_.size - offset,
           "Schreiben über das Ende des Puffers");
    if (data.empty()) {
        return;
    }
    std::memcpy(static_cast<std::byte*>(mapped_) + offset, data.data(), data.size());
    // Auf Speicher ohne HOST_COHERENT muss die Änderung ausdrücklich sichtbar werden.
    check(vmaFlushAllocation(context_->allocator, allocation_, offset, data.size()),
          "vmaFlushAllocation");
}

void VulkanBuffer::read(u64 offset, std::span<std::byte> data) const {
    verify(desc_.memory == MemoryUsage::CpuRead, "read() nur für Puffer mit MemoryUsage::CpuRead");
    verify(offset <= desc_.size && data.size() <= desc_.size - offset,
           "Lesen über das Ende des Puffers");
    if (data.empty()) {
        return;
    }
    // Auf Speicher ohne HOST_COHERENT müssen Schreibzugriffe der GPU ausdrücklich sichtbar werden.
    check(vmaInvalidateAllocation(context_->allocator, allocation_, offset, data.size()),
          "vmaInvalidateAllocation");
    std::memcpy(data.data(), static_cast<const std::byte*>(mapped_) + offset, data.size());
}

Result<std::unique_ptr<Buffer>> create_buffer(DeviceContext& context, const BufferDesc& desc) {
    if (desc.size == 0) {
        return std::unexpected("Puffer mit Größe 0");
    }
    // Jeder Puffer kann Quelle und Ziel einer Kopie sein (upload(), copy_buffer()); das kostet
    // nichts.
    VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                               VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (has(desc.usage, BufferUsage::Index)) {
        usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    }
    if (has(desc.usage, BufferUsage::Indirect)) {
        usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    }
    // Mit Raytracing (R6.6) kann jeder Puffer Eingabe beim Bau einer Beschleunigungsstruktur sein
    // (Geometrie, Instanzen der TLAS); auch das kostet nichts.
    if (context.ray_tracing) {
        usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    }
    // Puffer im GPU-Speicher sind Ziele von Uploads und gehören mit Transfer-Queue beiden
    // Familien (TD-17).
    VkSharingMode sharing = VK_SHARING_MODE_EXCLUSIVE;
    u32 family_count = 0;
    const u32* families = nullptr;
    if (desc.memory == MemoryUsage::Gpu) {
        context.shared_with_transfer(sharing, family_count, families);
    }
    const VkBufferCreateInfo buffer_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = desc.size,
        .usage = usage,
        .sharingMode = sharing,
        .queueFamilyIndexCount = family_count,
        .pQueueFamilyIndices = families,
    };
    VmaAllocationCreateInfo allocation_info{.usage = VMA_MEMORY_USAGE_AUTO};
    if (desc.memory == MemoryUsage::CpuWrite) {
        // Sequentielles Schreiben von der CPU: Mit Resizable BAR landet der Puffer im
        // GPU-Speicher, sonst im Systemspeicher, den die GPU über PCIe liest.
        allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                VMA_ALLOCATION_CREATE_MAPPED_BIT;
    } else if (desc.memory == MemoryUsage::CpuRead) {
        // Zufälliger Zugriff der CPU: Speicher mit Cache im System, den die GPU über PCIe
        // beschreibt.
        allocation_info.flags =
            VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
    } else {
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        request_poison(context, allocation_info);
    }
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo allocated{};
    if (const VkResult result = vmaCreateBuffer(context.allocator, &buffer_info, &allocation_info,
                                                &buffer, &allocation, &allocated);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vmaCreateBuffer", result));
    }
    poison(context, allocation, allocated);
    const VkBufferDeviceAddressInfo address_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
        .buffer = buffer,
    };
    const VkDeviceAddress address = vkGetBufferDeviceAddress(context.device, &address_info);
    return std::make_unique<VulkanBuffer>(context, buffer, allocation, allocated.pMappedData, desc,
                                          address);
}

Result<std::unique_ptr<Sampler>> create_sampler(DeviceContext& context, const SamplerDesc& desc) {
    const auto filter = [](Filter value) {
        return value == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    };
    const auto address = [](AddressMode mode) {
        switch (mode) {
        case AddressMode::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case AddressMode::ClampToEdge: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        }
    };
    const f32 anisotropy = std::clamp(desc.anisotropy, 1.0f, context.max_anisotropy);
    const VkSamplerCreateInfo sampler_info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = filter(desc.mag_filter),
        .minFilter = filter(desc.min_filter),
        .mipmapMode = desc.mip_filter == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                        : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = address(desc.address_u),
        .addressModeV = address(desc.address_v),
        .addressModeW = address(desc.address_u),
        .anisotropyEnable = anisotropy > 1.0f ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = anisotropy,
        .maxLod = VK_LOD_CLAMP_NONE,
    };
    VkSampler sampler = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateSampler(context.device, &sampler_info, nullptr, &sampler);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vkCreateSampler", result));
    }
    const u32 index = context.bindless.allocate(BindlessKind::Sampler);
    if (index == invalid_index) {
        vkDestroySampler(context.device, sampler, nullptr);
        return std::unexpected("Kein freier Platz für Sampler im bindlosen Satz");
    }
    context.bindless.write_sampler(index, sampler);
    return std::make_unique<VulkanSampler>(context, sampler, index);
}

Result<std::unique_ptr<Shader>> create_shader(VkDevice device, const ShaderDesc& desc) {
    if (desc.spirv.empty()) {
        return std::unexpected("Shader ohne SPIR-V-Code");
    }
    const VkShaderModuleCreateInfo module_info{
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = desc.spirv.size_bytes(),
        .pCode = desc.spirv.data(),
    };
    VkShaderModule module = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateShaderModule(device, &module_info, nullptr, &module);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vkCreateShaderModule", result));
    }
    return std::make_unique<VulkanShader>(device, module, desc.stage, desc.entry_point);
}

Result<std::unique_ptr<Pipeline>> create_pipeline(DeviceContext& context,
                                                  const GraphicsPipelineDesc& desc) {
    const std::array<VkFormat, 2> color_formats{to_vk(desc.color_format),
                                                to_vk(desc.second_color_format)};
    const VkFormat color_format = color_formats[0];
    const bool with_color = color_format != VK_FORMAT_UNDEFINED;
    const bool with_second = with_color && color_formats[1] != VK_FORMAT_UNDEFINED;
    const u32 color_count = with_color ? (with_second ? 2u : 1u) : 0u;
    const bool with_mesh = desc.mesh != nullptr;
    if ((desc.vertex == nullptr) == !with_mesh || (with_color && desc.fragment == nullptr)) {
        return std::unexpected(
            "Pipeline braucht einen Vertex- oder einen Mesh-Shader und einen Fragment-Shader");
    }
    if ((with_mesh || desc.task != nullptr) && !context.mesh_shader) {
        return std::unexpected("Mesh-Shader-Pipeline ohne die Stufe Mesh Shader");
    }
    if (!with_color && desc.depth_format == Format::Unknown) {
        return std::unexpected("Pipeline braucht ein Farb- oder Tiefenformat");
    }

    std::array<VkPipelineShaderStageCreateInfo, 3> stages{};
    u32 stage_count = 0;
    const auto add_stage = [&](const Shader* shader, VkShaderStageFlagBits stage) {
        if (shader == nullptr) {
            return;
        }
        const auto& vulkan_shader = static_cast<const VulkanShader&>(*shader);
        stages[stage_count++] = VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = stage,
            .module = vulkan_shader.module(),
            .pName = vulkan_shader.entry_point().c_str(),
        };
    };
    add_stage(desc.vertex, VK_SHADER_STAGE_VERTEX_BIT);
    add_stage(desc.task, VK_SHADER_STAGE_TASK_BIT_EXT);
    add_stage(desc.mesh, VK_SHADER_STAGE_MESH_BIT_EXT);
    add_stage(desc.fragment, VK_SHADER_STAGE_FRAGMENT_BIT);

    const VkPipelineVertexInputStateCreateInfo vertex_input{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    const VkPipelineInputAssemblyStateCreateInfo input_assembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    const VkPipelineViewportStateCreateInfo viewport{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    const VkFormat depth_format = to_vk(desc.depth_format);
    if (desc.depth_format != Format::Unknown && !is_depth(desc.depth_format)) {
        return std::unexpected("Das Tiefenformat der Pipeline ist kein Tiefenformat");
    }
    const bool with_depth = depth_format != VK_FORMAT_UNDEFINED;

    const VkPipelineRasterizationStateCreateInfo rasterization{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = desc.cull_mode == CullMode::Back ? VkCullModeFlags{VK_CULL_MODE_BACK_BIT}
                                                     : VkCullModeFlags{VK_CULL_MODE_NONE},
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .depthBiasEnable =
            desc.depth_bias_constant != 0.0f || desc.depth_bias_slope != 0.0f ? VK_TRUE : VK_FALSE,
        .depthBiasConstantFactor = desc.depth_bias_constant,
        .depthBiasSlopeFactor = desc.depth_bias_slope,
        .lineWidth = 1.0f,
    };
    const VkPipelineMultisampleStateCreateInfo multisample{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    VkCompareOp compare = VK_COMPARE_OP_LESS_OR_EQUAL;
    switch (desc.depth_compare) {
    case CompareOp::LessOrEqual: compare = VK_COMPARE_OP_LESS_OR_EQUAL; break;
    case CompareOp::Greater: compare = VK_COMPARE_OP_GREATER; break;
    case CompareOp::GreaterOrEqual: compare = VK_COMPARE_OP_GREATER_OR_EQUAL; break;
    case CompareOp::Always: compare = VK_COMPARE_OP_ALWAYS; break;
    }
    const VkPipelineDepthStencilStateCreateInfo depth_stencil{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = with_depth ? VK_TRUE : VK_FALSE,
        .depthWriteEnable = with_depth && desc.depth_write ? VK_TRUE : VK_FALSE,
        .depthCompareOp = compare,
    };
    const bool alpha = desc.blend == BlendMode::Alpha;
    const bool premultiplied = desc.blend == BlendMode::Premultiplied;
    std::array<VkPipelineColorBlendAttachmentState, 2> blend_attachments{};
    VkPipelineColorBlendAttachmentState& blend_attachment = blend_attachments[0];
    blend_attachment = {
        .blendEnable = alpha || premultiplied ? VK_TRUE : VK_FALSE,
        .srcColorBlendFactor = premultiplied ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = premultiplied ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor =
            premultiplied ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    // Das zweite Ziel wird nie gemischt, nur geschrieben oder gar nicht angefasst.
    blend_attachments[1] = {
        .blendEnable = VK_FALSE,
        .colorWriteMask =
            desc.second_color_write
                ? VkColorComponentFlags{VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT}
                : VkColorComponentFlags{0},
    };
    const VkPipelineColorBlendStateCreateInfo blend{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = color_count,
        .pAttachments = with_color ? blend_attachments.data() : nullptr,
    };
    const std::array dynamic_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamic{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data(),
    };
    const VkPipelineRenderingCreateInfo rendering{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = color_count,
        .pColorAttachmentFormats = with_color ? color_formats.data() : nullptr,
        .depthAttachmentFormat = depth_format,
    };

    const VkGraphicsPipelineCreateInfo pipeline_info{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &rendering,
        .stageCount = stage_count,
        .pStages = stages.data(),
        // Mesh Shader geben Dreiecke selbst aus; ohne Vertex-Eingabe und Topologie.
        .pVertexInputState = with_mesh ? nullptr : &vertex_input,
        .pInputAssemblyState = with_mesh ? nullptr : &input_assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &rasterization,
        .pMultisampleState = &multisample,
        .pDepthStencilState = &depth_stencil,
        .pColorBlendState = &blend,
        .pDynamicState = &dynamic,
        .layout = context.bindless.pipeline_layout(),
    };
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateGraphicsPipelines(context.device, VK_NULL_HANDLE, 1,
                                                          &pipeline_info, nullptr, &pipeline);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vkCreateGraphicsPipelines", result));
    }
    return std::make_unique<VulkanPipeline>(context, pipeline, VK_PIPELINE_BIND_POINT_GRAPHICS);
}

Result<std::unique_ptr<Pipeline>> create_compute_pipeline(DeviceContext& context,
                                                          const ComputePipelineDesc& desc) {
    if (desc.compute == nullptr) {
        return std::unexpected("Compute-Pipeline braucht einen Shader");
    }
    const auto& shader = static_cast<const VulkanShader&>(*desc.compute);
    if (shader.stage() != ShaderStage::Compute) {
        return std::unexpected("Der Shader der Compute-Pipeline ist kein Compute-Shader");
    }
    const VkComputePipelineCreateInfo pipeline_info{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = shader.module(),
                .pName = shader.entry_point().c_str(),
            },
        .layout = context.bindless.pipeline_layout(),
    };
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateComputePipelines(context.device, VK_NULL_HANDLE, 1,
                                                         &pipeline_info, nullptr, &pipeline);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vkCreateComputePipelines", result));
    }
    return std::make_unique<VulkanPipeline>(context, pipeline, VK_PIPELINE_BIND_POINT_COMPUTE);
}

// --- Beschleunigungsstrukturen (R6.6) ---------------------------------------------------------

BlasGeometry blas_geometry(std::span<const BlasTriangles> geometry) {
    BlasGeometry result;
    result.geometries.reserve(geometry.size());
    for (const BlasTriangles& triangles : geometry) {
        result.geometries.push_back(VkAccelerationStructureGeometryKHR{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
            .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
            .geometry =
                {.triangles =
                     {
                         .sType =
                             VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                         .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                         .vertexData = {.deviceAddress = triangles.vertex_address},
                         .vertexStride = triangles.vertex_stride,
                         .maxVertex = triangles.max_vertex,
                         .indexType = VK_INDEX_TYPE_UINT32,
                         .indexData = {.deviceAddress = triangles.index_address},
                     }},
            .flags = triangles.opaque ? VkGeometryFlagsKHR{VK_GEOMETRY_OPAQUE_BIT_KHR}
                                      : VkGeometryFlagsKHR{0},
        });
        result.ranges.push_back({.primitiveCount = triangles.triangle_count});
        result.triangle_counts.push_back(triangles.triangle_count);
    }
    return result;
}

VkBuildAccelerationStructureFlagsKHR build_flags(BuildPreference preference) {
    return preference == BuildPreference::FastTrace
               ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR
               : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
}

VkAccelerationStructureGeometryKHR tlas_geometry(u64 address) {
    return VkAccelerationStructureGeometryKHR{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
        .geometry =
            {.instances =
                 {
                     .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
                     .arrayOfPointers = VK_FALSE,
                     .data = {.deviceAddress = address},
                 }},
    };
}

namespace {

AccelerationSizes sizes_of(VkDevice device, const VkAccelerationStructureBuildGeometryInfoKHR& info,
                           const u32* counts) {
    VkAccelerationStructureBuildSizesInfoKHR sizes{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                            &info, counts, &sizes);
    return {.structure = sizes.accelerationStructureSize, .scratch = sizes.buildScratchSize};
}

} // namespace

AccelerationSizes blas_sizes(VkDevice device, std::span<const BlasTriangles> geometry,
                             BuildPreference preference) {
    const BlasGeometry blas = blas_geometry(geometry);
    const VkAccelerationStructureBuildGeometryInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
        .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
        .flags = build_flags(preference),
        .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
        .geometryCount = static_cast<u32>(blas.geometries.size()),
        .pGeometries = blas.geometries.data(),
    };
    return sizes_of(device, info, blas.triangle_counts.data());
}

AccelerationSizes tlas_sizes(VkDevice device, u32 max_instances) {
    const VkAccelerationStructureGeometryKHR geometry = tlas_geometry(0);
    const VkAccelerationStructureBuildGeometryInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
        .type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
        .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
        .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
        .geometryCount = 1,
        .pGeometries = &geometry,
    };
    return sizes_of(device, info, &max_instances);
}

Result<std::unique_ptr<AccelerationStructure>>
create_acceleration_structure(DeviceContext& context, AccelerationType type, u64 size) {
    if (!context.ray_tracing) {
        return std::unexpected("Beschleunigungsstruktur ohne die Stufe Raytracing");
    }
    if (size == 0) {
        return std::unexpected("Beschleunigungsstruktur mit Größe 0");
    }
    const VkBufferCreateInfo buffer_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                 VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VmaAllocationCreateInfo allocation_info{.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    request_poison(context, allocation_info);
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo allocated{};
    if (const VkResult result = vmaCreateBuffer(context.allocator, &buffer_info, &allocation_info,
                                                &buffer, &allocation, &allocated);
        result != VK_SUCCESS) {
        return std::unexpected(failed("vmaCreateBuffer (Beschleunigungsstruktur)", result));
    }
    poison(context, allocation, allocated);
    const VkAccelerationStructureCreateInfoKHR create_info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
        .buffer = buffer,
        .size = size,
        .type = type == AccelerationType::Bottom ? VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR
                                                 : VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
    };
    VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
    if (const VkResult result =
            vkCreateAccelerationStructureKHR(context.device, &create_info, nullptr, &handle);
        result != VK_SUCCESS) {
        vmaDestroyBuffer(context.allocator, buffer, allocation);
        return std::unexpected(failed("vkCreateAccelerationStructureKHR", result));
    }
    const VkAccelerationStructureDeviceAddressInfoKHR address_info{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
        .accelerationStructure = handle,
    };
    const VkDeviceAddress address =
        vkGetAccelerationStructureDeviceAddressKHR(context.device, &address_info);
    return std::make_unique<VulkanAccelerationStructure>(context, type, size, buffer, allocation,
                                                         handle, address);
}

} // namespace ngine::rhi::vulkan
