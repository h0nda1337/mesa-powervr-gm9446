/* SPDX-License-Identifier: MIT
 * A small Vulkan 1.1 reference workload for the GM9446. No EGL, Mesa GL,
 * window system, Android permissions, private files or driver-specific APIs.
 */
#include <vulkan/vulkan.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "check_spirv.h"

#include "check_image.h"
enum { BYTES = 4*W*H };
#define FORMAT VK_FORMAT_R8G8B8A8_UNORM
#define CHECK(call) do { \
   VkResult result_ = (call); \
   if (result_ != VK_SUCCESS) { \
      fprintf(stderr, "check=%s result=%d\n", #call, (int)result_); \
      return 0; \
   } \
} while (0)

struct run {
   VkInstance instance;
   VkPhysicalDevice gpu;
   VkDevice device;
   uint32_t family;
   VkQueue queue;
   VkPhysicalDeviceMemoryProperties memory;
   VkBuffer readback;
   VkDeviceMemory cpu, local;
   void *mapped;
   int coherent;
   VkImage image;
   VkImageView view;
   VkRenderPass pass;
   VkFramebuffer fb;
   VkShaderModule vs, fs;
   VkPipelineLayout layout;
   VkPipeline pipeline;
   VkCommandPool pool;
   VkCommandBuffer cmd;
   VkQueryPool samples;
   VkFence fence;
   int busy;
};

static int
select_device(struct run *r)
{
   const VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "BloodRose Vulkan reference",
      .apiVersion = VK_API_VERSION_1_1,
   };
   const VkInstanceCreateInfo create = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   CHECK(vkCreateInstance(&create,NULL,&r->instance));
   VkPhysicalDevice devices[16];
   uint32_t n = 16;
   CHECK(vkEnumeratePhysicalDevices(r->instance,&n,devices));
   unsigned matches = 0;
   VkPhysicalDeviceProperties match = {0};
   for (unsigned i = 0; i < n; ++i) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(devices[i],&p);
      if (p.apiVersion < VK_API_VERSION_1_1)
         continue;
#ifdef ROSE_CPU_REFERENCE
      if (p.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU)
         continue;
#else
      if (p.deviceType != VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ||
          p.vendorID != 0x1010 || p.deviceID != 0x24208504 ||
          strcmp(p.deviceName,"PowerVR Rogue GM9446"))
         continue;
#endif
      r->gpu = devices[i];
      match = p;
      ++matches;
   }
   if (matches != 1) {
      fprintf(stderr,"matching_devices=%u\n",matches);
      return 0;
   }
#ifdef ROSE_CPU_REFERENCE
   printf("stage=device reference=cpu api=%u\n",match.apiVersion);
#else
   printf("stage=device name=GM9446 type=integrated vendor=0x%04x id=0x%08x api=%u driver=%u\n",
          match.vendorID,match.deviceID,match.apiVersion,match.driverVersion);
#endif
   VkFormatProperties formats;
   vkGetPhysicalDeviceFormatProperties(r->gpu,FORMAT,&formats);
   VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                               VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
   VkPhysicalDeviceFeatures features;
   vkGetPhysicalDeviceFeatures(r->gpu,&features);
   if ((formats.optimalTilingFeatures & need) != need || !features.occlusionQueryPrecise) {
      fprintf(stderr,"required=rgba8_color_transfer_src_and_precise_occlusion\n");
      return 0;
   }
   VkQueueFamilyProperties queues[32];
   n = 32;
   vkGetPhysicalDeviceQueueFamilyProperties(r->gpu,&n,queues);
   for (r->family = 0; r->family < n; ++r->family)
      if ((queues[r->family].queueFlags & VK_QUEUE_GRAPHICS_BIT) && queues[r->family].queueCount)
         break;
   if (r->family == n)
      return 0;
   const float priority = 1.0f;
   const VkDeviceQueueCreateInfo queue = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = r->family, .queueCount = 1, .pQueuePriorities = &priority,
   };
   const VkPhysicalDeviceFeatures enabled = { .occlusionQueryPrecise = VK_TRUE };
   const VkDeviceCreateInfo dc = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue, .pEnabledFeatures = &enabled,
   };
   CHECK(vkCreateDevice(r->gpu,&dc,NULL,&r->device));
   vkGetDeviceQueue(r->device,r->family,0,&r->queue);
   vkGetPhysicalDeviceMemoryProperties(r->gpu,&r->memory);
   return r->queue != VK_NULL_HANDLE;
}

static int
allocate(struct run *r, VkMemoryRequirements req, int host, VkDeviceMemory *memory)
{
   VkMemoryPropertyFlags required = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT : 0;
   VkMemoryPropertyFlags preferred = host ? VK_MEMORY_PROPERTY_HOST_COHERENT_BIT :
                                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
   unsigned best = UINT32_MAX;
   for (unsigned i = 0; i < r->memory.memoryTypeCount; ++i) {
      VkMemoryPropertyFlags flags = r->memory.memoryTypes[i].propertyFlags;
      if (!(req.memoryTypeBits & (1u << i)) || (flags & required) != required ||
          flags & (VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT | VK_MEMORY_PROPERTY_PROTECTED_BIT))
         continue;
      best = i;
      if ((flags & preferred) == preferred)
         break;
   }
   if (best == UINT32_MAX)
      return 0;
   VkMemoryAllocateInfo alloc = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size, .memoryTypeIndex = best,
   };
   CHECK(vkAllocateMemory(r->device,&alloc,NULL,memory));
   if (host)
      r->coherent = !!(r->memory.memoryTypes[best].propertyFlags &
                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   return 1;
}

static int
targets(struct run *r)
{
   VkBufferCreateInfo bc = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = BYTES,
      .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   CHECK(vkCreateBuffer(r->device,&bc,NULL,&r->readback));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(r->device,r->readback,&req);
   if (!allocate(r,req,1,&r->cpu))
      return 0;
   CHECK(vkBindBufferMemory(r->device,r->readback,r->cpu,0));
   CHECK(vkMapMemory(r->device,r->cpu,0,VK_WHOLE_SIZE,0,&r->mapped));

   VkImageCreateInfo ic = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D, .format = FORMAT, .extent = {W,H,1},
      .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   CHECK(vkCreateImage(r->device,&ic,NULL,&r->image));
   vkGetImageMemoryRequirements(r->device,r->image,&req);
   if (!allocate(r,req,0,&r->local))
      return 0;
   CHECK(vkBindImageMemory(r->device,r->image,r->local,0));
   VkImageViewCreateInfo vc = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = r->image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = FORMAT,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1},
   };
   CHECK(vkCreateImageView(r->device,&vc,NULL,&r->view));
   VkAttachmentDescription attachment = {
      .format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
   };
   const VkAttachmentReference color = {0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkSubpassDescription subpass = {
      .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
      .colorAttachmentCount = 1, .pColorAttachments = &color,
   };
   VkRenderPassCreateInfo pass = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &attachment,
      .subpassCount = 1, .pSubpasses = &subpass,
   };
   CHECK(vkCreateRenderPass(r->device,&pass,NULL,&r->pass));
   VkFramebufferCreateInfo fb = {
      .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
      .renderPass = r->pass, .attachmentCount = 1, .pAttachments = &r->view,
      .width = W, .height = H, .layers = 1,
   };
   CHECK(vkCreateFramebuffer(r->device,&fb,NULL,&r->fb));
   printf("stage=targets rgba8=%dx%d coherent=%d precise=1\n",W,H,r->coherent);
   return 1;
}

static int
pipeline(struct run *r)
{
   VkShaderModuleCreateInfo sc = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(check_vert), .pCode = check_vert,
   };
   CHECK(vkCreateShaderModule(r->device,&sc,NULL,&r->vs));
   sc.codeSize = sizeof(check_frag);
   sc.pCode = check_frag;
   CHECK(vkCreateShaderModule(r->device,&sc,NULL,&r->fs));
   VkPipelineShaderStageCreateInfo stages[2] = {
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = r->vs, .pName = "main" },
      { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = r->fs, .pName = "main" },
   };
   VkPushConstantRange phase = {VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(uint32_t)};
   VkPipelineLayoutCreateInfo lc = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pushConstantRangeCount = 1, .pPushConstantRanges = &phase,
   };
   CHECK(vkCreatePipelineLayout(r->device,&lc,NULL,&r->layout));
   VkPipelineVertexInputStateCreateInfo vertex = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
   };
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
   };
   VkViewport vp = {0,0,W,H,0,1};
   VkPipelineViewportStateCreateInfo viewport = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .pViewports = &vp, .scissorCount = 1,
   };
   VkPipelineRasterizationStateCreateInfo raster = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
      .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f,
   };
   VkPipelineMultisampleStateCreateInfo samples = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
   };
   VkPipelineColorBlendAttachmentState channel = {
      .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
   };
   VkPipelineColorBlendStateCreateInfo blend = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &channel,
   };
   const VkDynamicState axis = VK_DYNAMIC_STATE_SCISSOR;
   VkPipelineDynamicStateCreateInfo dynamics = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = 1, .pDynamicStates = &axis,
   };
   VkGraphicsPipelineCreateInfo create = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2, .pStages = stages, .pVertexInputState = &vertex,
      .pInputAssemblyState = &ia, .pViewportState = &viewport,
      .pRasterizationState = &raster, .pMultisampleState = &samples,
      .pColorBlendState = &blend, .pDynamicState = &dynamics,
      .layout = r->layout, .renderPass = r->pass,
   };
   CHECK(vkCreateGraphicsPipelines(r->device,VK_NULL_HANDLE,1,&create,NULL,&r->pipeline));
   const VkCommandPoolCreateInfo pc = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = r->family,
   };
   CHECK(vkCreateCommandPool(r->device,&pc,NULL,&r->pool));
   const VkCommandBufferAllocateInfo ca = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = r->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
   };
   CHECK(vkAllocateCommandBuffers(r->device,&ca,&r->cmd));
   const VkQueryPoolCreateInfo qc = {
      .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
      .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = 1,
   };
   CHECK(vkCreateQueryPool(r->device,&qc,NULL,&r->samples));
   const VkFenceCreateInfo fc = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   CHECK(vkCreateFence(r->device,&fc,NULL,&r->fence));
   return 1;
}

static int
record(struct run *r, uint32_t frame)
{
   VkCommandBuffer cmd = r->cmd;
   if (frame) {
      CHECK(vkResetFences(r->device,1,&r->fence));
      CHECK(vkResetCommandBuffer(cmd,0));
   }
   const VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   CHECK(vkBeginCommandBuffer(cmd,&begin));
   vkCmdResetQueryPool(cmd,r->samples,0,1);
   VkImageMemoryBarrier image = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = frame ? VK_ACCESS_TRANSFER_READ_BIT : 0,
      .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .oldLayout = frame ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
      .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = r->image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1},
   };
   vkCmdPipelineBarrier(cmd,frame ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,NULL,0,NULL,1,&image);
   const VkClearValue clear = {.color = {.float32 = {3.0f/255,1.0f/255,0,1}}};
   const VkRenderPassBeginInfo draw = {
      .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
      .renderPass = r->pass, .framebuffer = r->fb, .renderArea = {{0,0},{W,H}},
      .clearValueCount = 1, .pClearValues = &clear,
   };
   vkCmdBeginRenderPass(cmd,&draw,VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,r->pipeline);
   int32_t dx = (int32_t)frame, dy = (int32_t)(3*frame % 16);
   const VkRect2D scissor = {{dx,dy},{W-2u*(unsigned)dx,H-2u*(unsigned)dy}};
   vkCmdSetScissor(cmd,0,1,&scissor);
   vkCmdPushConstants(cmd,r->layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(frame),&frame);
   vkCmdBeginQuery(cmd,r->samples,0,VK_QUERY_CONTROL_PRECISE_BIT);
   if (frame < DRAWS)
      vkCmdDraw(cmd,3,1,0,0);
   vkCmdEndQuery(cmd,r->samples,0);
   vkCmdEndRenderPass(cmd);

   image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   image.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   image.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   image.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&image);
   const VkBufferImageCopy copy = {
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}, .imageExtent = {W,H,1},
   };
   vkCmdCopyImageToBuffer(cmd,r->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,r->readback,1,&copy);
   const VkBufferMemoryBarrier host = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = r->readback, .size = VK_WHOLE_SIZE,
   };
   vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                        0,0,NULL,1,&host,0,NULL);
   CHECK(vkEndCommandBuffer(cmd));
   return 1;
}

static int
submit_and_verify(struct run *r, uint32_t frame)
{
   const VkSubmitInfo submit = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1, .pCommandBuffers = &r->cmd,
   };
   CHECK(vkQueueSubmit(r->queue,1,&submit,r->fence));
   r->busy = 1;
   CHECK(vkWaitForFences(r->device,1,&r->fence,VK_TRUE,UINT64_C(3000000000)));
   r->busy = 0;
   if (!r->coherent) {
      const VkMappedMemoryRange range = {
         .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
         .memory = r->cpu, .offset = 0, .size = VK_WHOLE_SIZE,
      };
      CHECK(vkInvalidateMappedMemoryRanges(r->device,1,&range));
   }
   uint64_t samples = 0;
   CHECK(vkGetQueryPoolResults(r->device,r->samples,0,1,sizeof(samples),&samples,
                               sizeof(samples),VK_QUERY_RESULT_64_BIT));
   struct check_result v = compare_image(r->mapped,W,frame);
   printf("stage=draw frame=%u samples=%" PRIu64 " expected=%u pixels=%u"
          " mismatches=%u mirrored=%u crc=%08" PRIx32 "\n",frame,samples,v.covered,
          W*H,v.errors,v.mirrored,v.crc);
   return samples == v.covered && !v.errors && (!frame ? v.mirrored == W*H :
          frame == DRAWS ? !v.mirrored : v.mirrored > 0);
}

static void
release(struct run *r)
{
   if (r->device) {
      if (r->busy)
         (void)vkDeviceWaitIdle(r->device);
      if (r->mapped)
         vkUnmapMemory(r->device,r->cpu);
      vkDestroyFence(r->device,r->fence,NULL);
      vkDestroyCommandPool(r->device,r->pool,NULL);
      vkDestroyQueryPool(r->device,r->samples,NULL);
      vkDestroyPipeline(r->device,r->pipeline,NULL);
      vkDestroyPipelineLayout(r->device,r->layout,NULL);
      vkDestroyShaderModule(r->device,r->fs,NULL);
      vkDestroyShaderModule(r->device,r->vs,NULL);
      vkDestroyFramebuffer(r->device,r->fb,NULL);
      vkDestroyRenderPass(r->device,r->pass,NULL);
      vkDestroyImageView(r->device,r->view,NULL);
      vkDestroyImage(r->device,r->image,NULL);
      vkFreeMemory(r->device,r->local,NULL);
      vkDestroyBuffer(r->device,r->readback,NULL);
      vkFreeMemory(r->device,r->cpu,NULL);
      vkDestroyDevice(r->device,NULL);
   }
   if (r->instance)
      vkDestroyInstance(r->instance,NULL);
}

int
main(void)
{
   struct run state = {0};
   int rc = 4;
   const char *test = "device";
   setvbuf(stdout,NULL,_IONBF,0);
   if (!select_device(&state))
      goto done;
   test = "targets";
   if (!targets(&state))
      goto done;
   test = "pipeline";
   if (!pipeline(&state))
      goto done;
   for (uint32_t phase = 0; phase <= DRAWS; ++phase) {
      test = "commands";
      if (!record(&state,phase))
         goto done;
      test = "readback";
      if (!submit_and_verify(&state,phase))
         goto done;
   }
   rc = 0;
done:
   release(&state);
   if (rc) {
      printf("result=vulkan_failed stage=%s\n",test);
      return rc;
   }
#ifdef ROSE_CPU_REFERENCE
   puts("result=cpu_reference_ok");
#else
   puts("result=gm9446_vulkan_ok");
#endif
   return 0;
}
