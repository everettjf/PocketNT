// Runtime Vulkan loader for pntgpu and pntvk supporting both Android's system libvulkan.so
// and custom Adreno/Turnip drivers loaded through libadrenotools (or direct ICD dlopen fallback).
//
// Compile consumers with -DVK_NO_PROTOTYPES so every vk* call is guaranteed to dispatch through
// the active loader rather than accidentally hitting the system libvulkan.so PLT.
#pragma once

#include <vulkan/vulkan.h>

namespace vkload {

#define PNT_VK_GLOBAL_FUNCS(X) \
    X(vkCreateInstance) \
    X(vkEnumerateInstanceExtensionProperties)

#define PNT_VK_GLOBAL_OPT_FUNCS(X) \
    X(vkEnumerateInstanceVersion)

#define PNT_VK_INSTANCE_FUNCS(X) \
    X(vkDestroyInstance) \
    X(vkEnumeratePhysicalDevices) \
    X(vkEnumerateDeviceExtensionProperties) \
    X(vkCreateDevice) \
    X(vkGetDeviceProcAddr) \
    X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceFeatures) \
    X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkGetPhysicalDeviceFormatProperties) \
    X(vkGetPhysicalDeviceImageFormatProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties)

#define PNT_VK_INSTANCE_OPT_FUNCS(X) \
    X(vkGetPhysicalDeviceProperties2) \
    X(vkGetPhysicalDeviceFeatures2) \
    X(vkGetPhysicalDeviceMemoryProperties2) \
    X(vkGetPhysicalDeviceExternalBufferProperties)

// Device functions shared across pntgpu and pntvk.
// Excludes the 13 Vulkan 1.2/1.3 functions dynamically resolved by later_vk in driver/gpu/server.cpp
// and the extension functions fetched manually with vkGetDeviceProcAddr.
#define PNT_VK_DEVICE_FUNCS(X) \
    X(vkDestroyDevice) \
    X(vkDeviceWaitIdle) \
    X(vkGetDeviceQueue) \
    X(vkQueueSubmit) \
    X(vkQueueWaitIdle) \
    X(vkAllocateCommandBuffers) \
    X(vkFreeCommandBuffers) \
    X(vkBeginCommandBuffer) \
    X(vkEndCommandBuffer) \
    X(vkCreateCommandPool) \
    X(vkDestroyCommandPool) \
    X(vkResetCommandPool) \
    X(vkAllocateMemory) \
    X(vkFreeMemory) \
    X(vkMapMemory) \
    X(vkUnmapMemory) \
    X(vkFlushMappedMemoryRanges) \
    X(vkInvalidateMappedMemoryRanges) \
    X(vkGetBufferMemoryRequirements) \
    X(vkGetImageMemoryRequirements) \
    X(vkBindBufferMemory) \
    X(vkBindImageMemory) \
    X(vkCreateBuffer) \
    X(vkDestroyBuffer) \
    X(vkCreateBufferView) \
    X(vkDestroyBufferView) \
    X(vkCreateImage) \
    X(vkDestroyImage) \
    X(vkCreateImageView) \
    X(vkDestroyImageView) \
    X(vkCreateSampler) \
    X(vkDestroySampler) \
    X(vkCreateShaderModule) \
    X(vkDestroyShaderModule) \
    X(vkCreateDescriptorSetLayout) \
    X(vkCreateDescriptorPool) \
    X(vkResetDescriptorPool) \
    X(vkAllocateDescriptorSets) \
    X(vkUpdateDescriptorSets) \
    X(vkCreatePipelineCache) \
    X(vkGetPipelineCacheData) \
    X(vkCreatePipelineLayout) \
    X(vkDestroyPipelineLayout) \
    X(vkCreateGraphicsPipelines) \
    X(vkCreateComputePipelines) \
    X(vkDestroyPipeline) \
    X(vkCreateRenderPass) \
    X(vkDestroyRenderPass) \
    X(vkCreateFramebuffer) \
    X(vkDestroyFramebuffer) \
    X(vkCreateFence) \
    X(vkDestroyFence) \
    X(vkGetFenceStatus) \
    X(vkResetFences) \
    X(vkWaitForFences) \
    X(vkCreateSemaphore) \
    X(vkDestroySemaphore) \
    X(vkCreateQueryPool) \
    X(vkGetQueryPoolResults) \
    X(vkCmdBeginQuery) \
    X(vkCmdEndQuery) \
    X(vkCmdWriteTimestamp) \
    X(vkCmdBeginRenderPass) \
    X(vkCmdEndRenderPass) \
    X(vkCmdBindDescriptorSets) \
    X(vkCmdBindIndexBuffer) \
    X(vkCmdBindPipeline) \
    X(vkCmdBindVertexBuffers) \
    X(vkCmdBlitImage) \
    X(vkCmdClearAttachments) \
    X(vkCmdClearColorImage) \
    X(vkCmdClearDepthStencilImage) \
    X(vkCmdCopyBuffer) \
    X(vkCmdCopyBufferToImage) \
    X(vkCmdCopyImage) \
    X(vkCmdCopyImageToBuffer) \
    X(vkCmdDispatch) \
    X(vkCmdDispatchIndirect) \
    X(vkCmdDraw) \
    X(vkCmdDrawIndexed) \
    X(vkCmdDrawIndexedIndirect) \
    X(vkCmdDrawIndirect) \
    X(vkCmdFillBuffer) \
    X(vkCmdPipelineBarrier) \
    X(vkCmdResolveImage) \
    X(vkCmdSetBlendConstants) \
    X(vkCmdSetDepthBias) \
    X(vkCmdSetScissor) \
    X(vkCmdSetStencilCompareMask) \
    X(vkCmdSetStencilReference) \
    X(vkCmdSetStencilWriteMask) \
    X(vkCmdSetViewport) \
    X(vkCmdUpdateBuffer)

#define PNT_VK_DECL(name) extern PFN_##name p_##name;
PNT_VK_GLOBAL_FUNCS(PNT_VK_DECL)
PNT_VK_GLOBAL_OPT_FUNCS(PNT_VK_DECL)
PNT_VK_INSTANCE_FUNCS(PNT_VK_DECL)
PNT_VK_INSTANCE_OPT_FUNCS(PNT_VK_DECL)
PNT_VK_DEVICE_FUNCS(PNT_VK_DECL)
#undef PNT_VK_DECL

// Opens the active Vulkan library (custom driver from POCKETNT_VK_DRIVER / POCKETNT_GPU_DRIVER,
// or system libvulkan.so). Idempotent once opened; returns false on failure.
bool open_driver(const char* explicit_path = nullptr);

// Loads global entry points (vkCreateInstance, vkEnumerateInstanceExtensionProperties, ...).
bool load_global();

// Loads instance-level entry points for the given VkInstance.
bool load_instance(VkInstance instance);

// Loads device-level entry points for the given VkDevice (with instance fallback).
bool load_device(VkDevice device);

// Queries an entry point through the active loader.
PFN_vkVoidFunction get_instance_proc(VkInstance instance, const char* name);

// Active driver diagnostics.
bool using_custom();
bool used_adrenotools();
const char* driver_label();
const char* driver_path();
const char* last_error();

// Enables/disables Adreno GPU turbo clock hint when built with libadrenotools.
void set_turbo(bool enabled);

}  // namespace vkload

// Map all vk* symbols to loaded function pointers when VK_NO_PROTOTYPES is active.
#ifdef VK_NO_PROTOTYPES
#define vkCreateInstance vkload::p_vkCreateInstance
#define vkEnumerateInstanceExtensionProperties vkload::p_vkEnumerateInstanceExtensionProperties
#define vkEnumerateInstanceVersion vkload::p_vkEnumerateInstanceVersion
#define vkDestroyInstance vkload::p_vkDestroyInstance
#define vkEnumeratePhysicalDevices vkload::p_vkEnumeratePhysicalDevices
#define vkEnumerateDeviceExtensionProperties vkload::p_vkEnumerateDeviceExtensionProperties
#define vkCreateDevice vkload::p_vkCreateDevice
#define vkGetDeviceProcAddr vkload::p_vkGetDeviceProcAddr
#define vkGetPhysicalDeviceProperties vkload::p_vkGetPhysicalDeviceProperties
#define vkGetPhysicalDeviceFeatures vkload::p_vkGetPhysicalDeviceFeatures
#define vkGetPhysicalDeviceMemoryProperties vkload::p_vkGetPhysicalDeviceMemoryProperties
#define vkGetPhysicalDeviceFormatProperties vkload::p_vkGetPhysicalDeviceFormatProperties
#define vkGetPhysicalDeviceImageFormatProperties vkload::p_vkGetPhysicalDeviceImageFormatProperties
#define vkGetPhysicalDeviceQueueFamilyProperties vkload::p_vkGetPhysicalDeviceQueueFamilyProperties
#define vkGetPhysicalDeviceProperties2 vkload::p_vkGetPhysicalDeviceProperties2
#define vkGetPhysicalDeviceFeatures2 vkload::p_vkGetPhysicalDeviceFeatures2
#define vkGetPhysicalDeviceMemoryProperties2 vkload::p_vkGetPhysicalDeviceMemoryProperties2
#define vkGetPhysicalDeviceExternalBufferProperties vkload::p_vkGetPhysicalDeviceExternalBufferProperties
#define vkDestroyDevice vkload::p_vkDestroyDevice
#define vkDeviceWaitIdle vkload::p_vkDeviceWaitIdle
#define vkGetDeviceQueue vkload::p_vkGetDeviceQueue
#define vkQueueSubmit vkload::p_vkQueueSubmit
#define vkQueueWaitIdle vkload::p_vkQueueWaitIdle
#define vkAllocateCommandBuffers vkload::p_vkAllocateCommandBuffers
#define vkFreeCommandBuffers vkload::p_vkFreeCommandBuffers
#define vkBeginCommandBuffer vkload::p_vkBeginCommandBuffer
#define vkEndCommandBuffer vkload::p_vkEndCommandBuffer
#define vkCreateCommandPool vkload::p_vkCreateCommandPool
#define vkDestroyCommandPool vkload::p_vkDestroyCommandPool
#define vkResetCommandPool vkload::p_vkResetCommandPool
#define vkAllocateMemory vkload::p_vkAllocateMemory
#define vkFreeMemory vkload::p_vkFreeMemory
#define vkMapMemory vkload::p_vkMapMemory
#define vkUnmapMemory vkload::p_vkUnmapMemory
#define vkFlushMappedMemoryRanges vkload::p_vkFlushMappedMemoryRanges
#define vkInvalidateMappedMemoryRanges vkload::p_vkInvalidateMappedMemoryRanges
#define vkGetBufferMemoryRequirements vkload::p_vkGetBufferMemoryRequirements
#define vkGetImageMemoryRequirements vkload::p_vkGetImageMemoryRequirements
#define vkBindBufferMemory vkload::p_vkBindBufferMemory
#define vkBindImageMemory vkload::p_vkBindImageMemory
#define vkCreateBuffer vkload::p_vkCreateBuffer
#define vkDestroyBuffer vkload::p_vkDestroyBuffer
#define vkCreateBufferView vkload::p_vkCreateBufferView
#define vkDestroyBufferView vkload::p_vkDestroyBufferView
#define vkCreateImage vkload::p_vkCreateImage
#define vkDestroyImage vkload::p_vkDestroyImage
#define vkCreateImageView vkload::p_vkCreateImageView
#define vkDestroyImageView vkload::p_vkDestroyImageView
#define vkCreateSampler vkload::p_vkCreateSampler
#define vkDestroySampler vkload::p_vkDestroySampler
#define vkCreateShaderModule vkload::p_vkCreateShaderModule
#define vkDestroyShaderModule vkload::p_vkDestroyShaderModule
#define vkCreateDescriptorSetLayout vkload::p_vkCreateDescriptorSetLayout
#define vkCreateDescriptorPool vkload::p_vkCreateDescriptorPool
#define vkResetDescriptorPool vkload::p_vkResetDescriptorPool
#define vkAllocateDescriptorSets vkload::p_vkAllocateDescriptorSets
#define vkUpdateDescriptorSets vkload::p_vkUpdateDescriptorSets
#define vkCreatePipelineCache vkload::p_vkCreatePipelineCache
#define vkGetPipelineCacheData vkload::p_vkGetPipelineCacheData
#define vkCreatePipelineLayout vkload::p_vkCreatePipelineLayout
#define vkDestroyPipelineLayout vkload::p_vkDestroyPipelineLayout
#define vkCreateGraphicsPipelines vkload::p_vkCreateGraphicsPipelines
#define vkCreateComputePipelines vkload::p_vkCreateComputePipelines
#define vkDestroyPipeline vkload::p_vkDestroyPipeline
#define vkCreateRenderPass vkload::p_vkCreateRenderPass
#define vkDestroyRenderPass vkload::p_vkDestroyRenderPass
#define vkCreateFramebuffer vkload::p_vkCreateFramebuffer
#define vkDestroyFramebuffer vkload::p_vkDestroyFramebuffer
#define vkCreateFence vkload::p_vkCreateFence
#define vkDestroyFence vkload::p_vkDestroyFence
#define vkGetFenceStatus vkload::p_vkGetFenceStatus
#define vkResetFences vkload::p_vkResetFences
#define vkWaitForFences vkload::p_vkWaitForFences
#define vkCreateSemaphore vkload::p_vkCreateSemaphore
#define vkDestroySemaphore vkload::p_vkDestroySemaphore
#define vkCreateQueryPool vkload::p_vkCreateQueryPool
#define vkGetQueryPoolResults vkload::p_vkGetQueryPoolResults
#define vkCmdBeginQuery vkload::p_vkCmdBeginQuery
#define vkCmdEndQuery vkload::p_vkCmdEndQuery
#define vkCmdWriteTimestamp vkload::p_vkCmdWriteTimestamp
#define vkCmdBeginRenderPass vkload::p_vkCmdBeginRenderPass
#define vkCmdEndRenderPass vkload::p_vkCmdEndRenderPass
#define vkCmdBindDescriptorSets vkload::p_vkCmdBindDescriptorSets
#define vkCmdBindIndexBuffer vkload::p_vkCmdBindIndexBuffer
#define vkCmdBindPipeline vkload::p_vkCmdBindPipeline
#define vkCmdBindVertexBuffers vkload::p_vkCmdBindVertexBuffers
#define vkCmdBlitImage vkload::p_vkCmdBlitImage
#define vkCmdClearAttachments vkload::p_vkCmdClearAttachments
#define vkCmdClearColorImage vkload::p_vkCmdClearColorImage
#define vkCmdClearDepthStencilImage vkload::p_vkCmdClearDepthStencilImage
#define vkCmdCopyBuffer vkload::p_vkCmdCopyBuffer
#define vkCmdCopyBufferToImage vkload::p_vkCmdCopyBufferToImage
#define vkCmdCopyImage vkload::p_vkCmdCopyImage
#define vkCmdCopyImageToBuffer vkload::p_vkCmdCopyImageToBuffer
#define vkCmdDispatch vkload::p_vkCmdDispatch
#define vkCmdDispatchIndirect vkload::p_vkCmdDispatchIndirect
#define vkCmdDraw vkload::p_vkCmdDraw
#define vkCmdDrawIndexed vkload::p_vkCmdDrawIndexed
#define vkCmdDrawIndexedIndirect vkload::p_vkCmdDrawIndexedIndirect
#define vkCmdDrawIndirect vkload::p_vkCmdDrawIndirect
#define vkCmdFillBuffer vkload::p_vkCmdFillBuffer
#define vkCmdPipelineBarrier vkload::p_vkCmdPipelineBarrier
#define vkCmdResolveImage vkload::p_vkCmdResolveImage
#define vkCmdSetBlendConstants vkload::p_vkCmdSetBlendConstants
#define vkCmdSetDepthBias vkload::p_vkCmdSetDepthBias
#define vkCmdSetScissor vkload::p_vkCmdSetScissor
#define vkCmdSetStencilCompareMask vkload::p_vkCmdSetStencilCompareMask
#define vkCmdSetStencilReference vkload::p_vkCmdSetStencilReference
#define vkCmdSetStencilWriteMask vkload::p_vkCmdSetStencilWriteMask
#define vkCmdSetViewport vkload::p_vkCmdSetViewport
#define vkCmdUpdateBuffer vkload::p_vkCmdUpdateBuffer
#endif
