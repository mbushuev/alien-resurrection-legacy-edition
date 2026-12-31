// Single SDL game device, one graphics recording thread. The engine
// enables this layer only for its own Vulkan device creation.
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#define RQ_EXPORT __declspec(dllexport)
#else
#define RQ_EXPORT __attribute__((visibility("default")))
#endif
#define VK_NO_PROTOTYPES
#include <time.h>
#include <vulkan/vk_layer.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define OPS(X)                                                                                               \
    X(BeginCommandBuffer)                                                                                    \
    X(EndCommandBuffer) X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdDraw) X(DestroyDevice)                \
        X(CmdWriteTimestamp) X(GetQueryPoolResults) X(CreateQueryPool) X(DestroyQueryPool)                   \
            X(CmdResetQueryPool) X(GetDeviceQueue) X(CreateCommandPool) X(AllocateCommandBuffers)            \
                X(DestroyCommandPool) X(CreateBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory)       \
                    X(BindBufferMemory) X(MapMemory) X(UnmapMemory) X(GetBufferDeviceAddress)                \
                        X(DestroyBuffer) X(FreeMemory) X(CreateAccelerationStructureKHR)                     \
                            X(GetAccelerationStructureBuildSizesKHR) X(CmdBuildAccelerationStructuresKHR)    \
                                X(GetAccelerationStructureDeviceAddressKHR)                                  \
                                    X(DestroyAccelerationStructureKHR) X(QueueSubmit) X(ResetCommandPool)       \
                                        X(CreateDescriptorPool) X(DestroyDescriptorPool) X(QueuePresentKHR) \
    X(DeviceWaitIdle) X(CmdPipelineBarrier) X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences)
#define DECLARE(x) static PFN_vk##x v##x;
OPS(DECLARE)
static PFN_vkGetInstanceProcAddr gi;
static PFN_vkGetDeviceProcAddr gd;
static VkInstance instance;
static VkDevice device;
// Build the immutable section on the graphics queue before the first draw.
// The live mesh is submitted at the next render pass.
#include <stdlib.h>
static _Noreturn void fail(int line) {
    fprintf(stderr, "Ray Query failed at line %d\n", line);
    fflush(stderr);
    _Exit(3);
}
#include "src/render/ray_scene.h"
static uint32_t family;
static VkPhysicalDeviceMemoryProperties mem;
#define OK(call)                                                                                             \
    do {                                                                                                     \
        VkResult result = (call);                                                                            \
        if (result != VK_SUCCESS) {                                                                          \
            fprintf(stderr, "RQ line %d failed (%d)\n", __LINE__, result);                                   \
            fail(__LINE__);                                                                                  \
        }                                                                                                    \
    } while (0)
typedef struct {
    VkBuffer buf;
    VkDeviceMemory memory;
    VkDeviceAddress addr;
    VkDeviceSize capacity;
    void *mapped;
} Buffer;
typedef struct {
    Buffer b;
    VkAccelerationStructureKHR obj;
    VkDeviceAddress addr;
} Scene;
// One graphics queue. Keep the last section alive during the hand-off.
// Its last draw precedes the next build fence in submission order.
static Scene bottom, top, retired_bottom, retired_top;
static struct {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence done;
    Buffer vertices, instances, blas, tlas;
} upload;
static Buffer new_buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, const void *input, bool host) {
    Buffer b = {.capacity = bytes};
    VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .size = bytes,
                             .usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    OK(vCreateBuffer(device, &ci, NULL, &b.buf));
    VkMemoryRequirements req;
    vGetBufferMemoryRequirements(device, b.buf, &req);
    uint32_t need = host ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
                          : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    uint32_t idx = 0;
    for (; idx < mem.memoryTypeCount; ++idx)
        if ((req.memoryTypeBits & (1u << idx)) && (mem.memoryTypes[idx].propertyFlags & need) == need)
            break;
    if (idx >= mem.memoryTypeCount)
        fail(__LINE__);
    VkMemoryAllocateFlagsInfo flags = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                                       .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                               .pNext = &flags,
                               .allocationSize = req.size,
                               .memoryTypeIndex = idx};
    OK(vAllocateMemory(device, &ai, NULL, &b.memory));
    OK(vBindBufferMemory(device, b.buf, b.memory, 0));
    if (host) {
        void *ptr = NULL;
        OK(vMapMemory(device, b.memory, 0, bytes, 0, &ptr));
        if (input) memcpy(ptr, input, bytes);
        b.mapped = ptr;
    }
    VkBufferDeviceAddressInfo addr = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b.buf};
    b.addr = vGetBufferDeviceAddress(device, &addr);
    return b;
}
static Buffer allocate(VkDeviceSize bytes, VkBufferUsageFlags usage, const void *input) {
    return new_buffer(bytes, usage, input, input != NULL);
}
static void release(Buffer b) {
    if (b.mapped)
        vUnmapMemory(device, b.memory);
    vDestroyBuffer(device, b.buf, NULL);
    vFreeMemory(device, b.memory, NULL);
}
static Buffer fill(Buffer b, VkDeviceSize bytes, const void *ptr) {
    if (b.capacity < bytes) {
        if (b.buf)
            release(b);
        return allocate(bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, ptr);
    }
    memcpy(b.mapped, ptr, bytes);
    return b;
}
static void clear_scene(Scene *s) {
    if (!s->obj) return;
    vDestroyAccelerationStructureKHR(device, s->obj, NULL);
    release(s->b);
    *s = (Scene){0};
}
// Only called after the device is idle at teardown.
static void clear_rq(void) {
    if (!upload.pool) return;
    vDestroyCommandPool(device, upload.pool, NULL);
    vDestroyFence(device, upload.done, NULL);
    clear_scene(&top);
    clear_scene(&retired_top);
    clear_scene(&bottom);
    clear_scene(&retired_bottom);
    release(upload.vertices);
    release(upload.instances);
    release(upload.blas);
    release(upload.tlas);
    memset(&upload, 0, sizeof upload);
}
static void reserve_scene(Scene *scene, VkAccelerationStructureTypeKHR type, VkDeviceSize bytes) {
    if (scene->b.capacity < bytes) {
        if (scene->obj) {
            vDestroyAccelerationStructureKHR(device, scene->obj, NULL);
            release(scene->b);
        }
        VkDeviceSize capacity = (bytes + 65535) & ~65535ull;
        scene->b = allocate(capacity, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, NULL);
        VkAccelerationStructureCreateInfoKHR ci = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
            .buffer = scene->b.buf,
            .size = capacity,
            .type = type};
        OK(vCreateAccelerationStructureKHR(device, &ci, NULL, &scene->obj));
        VkAccelerationStructureDeviceAddressInfoKHR address = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
            .accelerationStructure = scene->obj};
        scene->addr = vGetAccelerationStructureDeviceAddressKHR(device, &address);
    }
}
// On AMD APUs the cost of a higher quality moving BLAS is repaid by
// dense, animated meshes hit by many shadow and bounce rays. Keep the
// inexpensive build for the TLAS, doors and other small batches.
static bool dense_trace;
static Buffer record(VkCommandBuffer cmd, Scene *scene, VkAccelerationStructureGeometryKHR *geo,
                     uint32_t count, uint32_t solid, Buffer scratch) {
    VkAccelerationStructureBuildGeometryInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
        .type = geo->geometryType == VK_GEOMETRY_TYPE_INSTANCES_KHR
                    ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
                    : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
        // The section is shared for its lifetime. Moving geometry is
        // rebuilt on pose changes, often on consecutive door frames.
        .flags = (scene == &bottom || scene == &top || (dense_trace && count >= 1024))
                   ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR
                   : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR,
        .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
        .geometryCount = 1,
        .pGeometries = geo};
    VkAccelerationStructureGeometryKHR geos[2] = {*geo, *geo};
    uint32_t counts[2] = {count, 0};
    if (solid) {
        info.pGeometries = geos;
        geos[0].flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
        if (solid < count) {
            info.geometryCount = 2;
            counts[0] = solid;
            counts[1] = count - solid;
            geos[1].geometry.triangles.vertexData.deviceAddress += 36 * solid;
            geos[1].geometry.triangles.maxVertex = 3 * (count - solid) - 1;
        }
    }
    VkAccelerationStructureBuildSizesInfoKHR size = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    vGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info,
                                           counts, &size);
    // Reserve a second destination while the first MAP loads. The size
    // query above always uses the actual geometry. These are capacity
    // floors, not limits on the number of triangles or cutouts.
    VkDeviceSize bytes = size.accelerationStructureSize;
    if (info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR) {
        VkDeviceSize floor = scene == &bottom ? 2u*1024*1024 : 384u*1024;
        if (bytes < floor) bytes = floor;
        if (size.buildScratchSize < floor) size.buildScratchSize = floor;
    }
    reserve_scene(scene, info.type, bytes);
    if (scene == &bottom && !retired_bottom.obj) reserve_scene(&retired_bottom, info.type, bytes);
    if (scene == &top && !retired_top.obj) reserve_scene(&retired_top, info.type, bytes);
    if (scratch.capacity < size.buildScratchSize + 4096) {
        if (scratch.buf)
            release(scratch);
        scratch = allocate((size.buildScratchSize + 4096 + 65535) & ~65535ull,
                           VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, NULL);
    }
    info.scratchData.deviceAddress = (scratch.addr + 4095) & ~4095ull;
    info.dstAccelerationStructure = scene->obj;
    VkAccelerationStructureBuildRangeInfoKHR range[2] = {{.primitiveCount = counts[0]},
                                                         {.primitiveCount = counts[1]}};
    const VkAccelerationStructureBuildRangeInfoKHR *ranges[] = {range};
    vCmdBuildAccelerationStructuresKHR(cmd, 1, &info, ranges);
    VkMemoryBarrier bar = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                           .srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                           .dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR};
    vCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        0, 1, &bar, 0, NULL, 0, NULL);
    return scratch;
}
static void upload_positions(Buffer *dst, const RayFace *faces, uint32_t count, VkDeviceSize minimum) {
    // Write once to coherent memory after retiring its prior build.
    VkDeviceSize vertexBytes = 9 * count * sizeof(float);
    if (dst->capacity < vertexBytes) {
        if (dst->buf) release(*dst);
        VkDeviceSize capacity = vertexBytes < minimum ? minimum : vertexBytes;
        *dst = new_buffer(capacity,
           VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, NULL, true);
    }
    float *v = dst->mapped;
    for (unsigned i = 0; i < count; i++)
        for (unsigned j = 0; j < 3; j++) {
            float a = faces[i].a[j];
            v[i * 9 + j] = a;
            v[i * 9 + 3 + j] = a + faces[i].ab[j];
            v[i * 9 + 6 + j] = a + faces[i].ac[j];
        }
}
RQ_EXPORT uint64_t build_section_rq(const RayFace *faces, uint32_t count, uint32_t solid) {
    if (!device || !count || count > SECTION_LIMIT)
        fail(__LINE__);
    fprintf(stderr, "[RQ] Opaque %u/%u\n", solid, count);
    VkQueue queue;
    vGetDeviceQueue(device, family, 0, &queue);
    if (upload.done) {
        // Recycle the staging and scratch buffers of the preceding build,
        // never wait on the current section's draws or the present queue.
        OK(vWaitForFences(device, 1, &upload.done, VK_TRUE, UINT64_MAX));
        OK(vResetFences(device, 1, &upload.done));
        OK(vResetCommandPool(device, upload.pool, 0));
        Scene last = bottom;
        bottom = retired_bottom;
        retired_bottom = last;
        last = top;
        top = retired_top;
        retired_top = last;
    } else {
        VkCommandPoolCreateInfo pc = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                      .queueFamilyIndex = family};
        OK(vCreateCommandPool(device, &pc, NULL, &upload.pool));
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                          .commandPool = upload.pool,
                                          .commandBufferCount = 1};
        OK(vAllocateCommandBuffers(device, &ai, &upload.cmd));
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        OK(vCreateFence(device, &fi, NULL, &upload.done));
    }
    VkCommandBuffer cmd = upload.cmd;
    VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    OK(vBeginCommandBuffer(cmd, &begin));
    upload_positions(&upload.vertices, faces, count, 512*1024);
    VkAccelerationStructureGeometryKHR tri = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
        .geometry.triangles = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                               .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                               .vertexData.deviceAddress = upload.vertices.addr,
                               .vertexStride = 12,
                               .maxVertex = count * 3 - 1,
                               .indexType = VK_INDEX_TYPE_NONE_KHR}};
    upload.blas = record(cmd, &bottom, &tri, count, solid, upload.blas);
    VkAccelerationStructureInstanceKHR inst = {.transform.matrix = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}},
                                               .mask = 255,
                                               .flags =
                                                   VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR,
                                               .accelerationStructureReference = bottom.addr};
    upload.instances = fill(upload.instances, sizeof(inst), &inst);
    VkAccelerationStructureGeometryKHR scene = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
        .geometry.instances = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
                               .data.deviceAddress = upload.instances.addr}};
    upload.tlas = record(cmd, &top, &scene, 1, 0, upload.tlas);
    OK(vEndCommandBuffer(cmd));
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
    // record() publishes AS writes to subsequent AS builds and fragment
    // reads on the same queue, including the first live TLAS of this MAP.
    OK(vQueueSubmit(queue, 1, &submit, upload.done));
    fprintf(stderr, "[RQ] Submitted %u section triangles, valid address %d\n", count, top.addr != 0);
    return top.addr;
}

// Data for one in-flight command buffer. The graphics queue owns the BLAS
// and its scratch until SDL begins recording the same buffer again.
typedef struct Motion {
    Scene live, combo;
    Buffer vertices, instances, bl, tl;
    unsigned refs;
    struct Motion *next;
} Motion;
// A scene can be read by either display page and by multiple commands
// in flight. Only recycle after both owners and every command release it.
static Motion *spare;
static void drop(Motion *m) {
    if (m && !--m->refs) {
        m->next = spare;
        spare = m;
    }
}
static void release_spare(void) {
    while (spare) {
        Motion *m = spare;
        spare = m->next;
        vDestroyAccelerationStructureKHR(device, m->combo.obj, NULL);
        vDestroyAccelerationStructureKHR(device, m->live.obj, NULL);
        release(m->live.b);
        release(m->combo.b);
        release(m->vertices);
        release(m->instances);
        release(m->bl);
        release(m->tl);
        free(m);
    }
}
typedef struct Use {
    Motion *obj;
    struct Use *next;
} Use;
static Motion *pages[2];
static unsigned viewport;
static void release_motion(Use *link) {
    while (link) {
        Use *next = link->next;
        drop(link->obj);
        free(link);
        link = next;
    }
}
static Use *retain(Use *used) {
    for (int i = 0; i < 2; ++i) {
        Motion *m = pages[i];
        if (!m)
            continue;
        Use *link = used;
        while (link && link->obj != m)
            link = link->next;
        if (!link) {
            link = malloc(sizeof *link);
            if (!link)
                fail(__LINE__);
            *link = (Use){m, used};
            used = link;
            ++m->refs;
        }
    }
    return used;
}
static const RayFace *pending;
static uint32_t live_count, live_opaque;
static uint64_t *result_address;
RQ_EXPORT void submit_moving(const RayFace *faces, uint32_t count, uint64_t *address, unsigned page, uint32_t solid) {
    live_opaque = solid;
    viewport = page;
    if (page >= 2 || !count || count > RAY_LIMIT || !bottom.obj || pending)
        fail(__LINE__);
    pending = faces;
    live_count = count;
    result_address = address;
}
static void record_motion(VkCommandBuffer cmd) {
    Motion *m = spare;
    if (m)
        spare = m->next;
    else
        m = calloc(1, sizeof *m);
    if (!m)
        fail(__LINE__);
    m->refs = 1;
    uint32_t count = live_count;
    const RayFace *faces = pending;
    pending = NULL;
    // A free motion page has no live reader. Avoid a transient heap
    // copy and tiny reallocations on every change of actor population.
    upload_positions(&m->vertices, faces, count, RAY_LIMIT * 9 * sizeof(float));
    VkAccelerationStructureGeometryKHR tri = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
        .geometry.triangles = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                               .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                               .vertexData.deviceAddress = m->vertices.addr,
                               .vertexStride = 12,
                               .maxVertex = count * 3 - 1,
                               .indexType = VK_INDEX_TYPE_NONE_KHR}};
    m->bl = record(cmd, &m->live, &tri, count, live_opaque, m->bl);
    VkAccelerationStructureInstanceKHR inst[2] = {0};
    for (int i = 0; i < 2; i++) {
        for (int j = 0; j < 3; j++)
            inst[i].transform.matrix[j][j] = 1;
        inst[i].mask = 255;
        inst[i].instanceCustomIndex = i;
        inst[i].flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        inst[i].accelerationStructureReference = i ? m->live.addr : bottom.addr;
    }
    m->instances = fill(m->instances, sizeof(inst), inst);
    VkAccelerationStructureGeometryKHR scene = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
        .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
        .geometry.instances = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
                               .data.deviceAddress = m->instances.addr}};
    m->tl = record(cmd, &m->combo, &scene, 2, 0, m->tl);
    *result_address = m->combo.addr;
    drop(pages[viewport]);
    pages[viewport] = m;
}
static float period;
static FILE *file;
enum { CAP = 512 };
typedef struct {
    Use *motion;
    VkCommandBuffer cb;
    VkQueryPool qp;
    unsigned n, w[CAP], h[CAP], draws[CAP], verts[CAP];
    long long end;
} Record;
// Upload bursts can allocate many command buffers that never render.
static Record *slots;
static size_t used, capacity;
static Record *find(VkCommandBuffer c) {
    for (size_t i = 0; i < used; i++)
        if (slots[i].cb == c)
            return slots + i;
    return NULL;
}
static void collect(Record *p) {
    if (!p->qp || !p->n || !p->end || !file)
        return;
    uint64_t stamp[2 * CAP];
    VkResult r =
        vGetQueryPoolResults(device, p->qp, 0, p->n * 2, sizeof stamp, stamp, 8, VK_QUERY_RESULT_64_BIT);
    if (r == VK_SUCCESS) {
        for (unsigned i = 0; i < p->n; i++)
            fprintf(file, "%lld,%u,%u,%u,%u,%u,%.3f,%.3f\n", p->end, i, p->w[i], p->h[i], p->draws[i],
                    p->verts[i], (stamp[2 * i + 1] - stamp[2 * i]) * period * 0.001,
                    (stamp[2 * i + 1] - stamp[0]) * period * 0.001);
    }
}
static VkResult VKAPI_CALL begin(VkCommandBuffer c, const VkCommandBufferBeginInfo *i) {
    VkResult r = vBeginCommandBuffer(c, i);
    if (r != VK_SUCCESS || i->flags & VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT)
        return r;
    Record *p = find(c);
    if (p) {
        release_motion(p->motion);
        p->motion = NULL;
        collect(p);
        p->n = 0;
        p->end = 0;
        if (p->qp)
            vCmdResetQueryPool(c, p->qp, 0, CAP * 2);
    }
    return r;
}
static Record *new_pass_buffer(VkCommandBuffer c) {
    if (used == capacity) {
        capacity = capacity ? 2 * capacity : 16;
        slots = realloc(slots, capacity * sizeof *slots);
        if (!slots)
            fail(__LINE__);
    }
    Record *p = slots + used++;
    *p = (Record){.cb = c};
    if (file) {
        VkQueryPoolCreateInfo t = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                   .queryType = VK_QUERY_TYPE_TIMESTAMP,
                                   .queryCount = CAP * 2};
        OK(vCreateQueryPool(device, &t, NULL, &p->qp));
        vCmdResetQueryPool(c, p->qp, 0, CAP * 2);
    }
    return p;
}
static VkResult VKAPI_CALL end(VkCommandBuffer c) {
    Record *p = find(c);
    if (p && file) {
#ifdef _WIN32
        LARGE_INTEGER q, hz;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&q);
        p->end = (long long)(q.QuadPart * 1.0e6 / hz.QuadPart);
#else
        struct timespec q;
        clock_gettime(CLOCK_MONOTONIC, &q);
        p->end = q.tv_sec * 1000000LL + q.tv_nsec / 1000;
#endif
    }
    return vEndCommandBuffer(c);
}
static void VKAPI_CALL start(VkCommandBuffer c, const VkRenderPassBeginInfo *i, VkSubpassContents s) {
    Record *p = find(c);
    if (!p)
        p = new_pass_buffer(c);
    if (p->qp && p->n < CAP) {
        int k = p->n;
        p->w[k] = i->renderArea.extent.width;
        p->h[k] = i->renderArea.extent.height;
        p->draws[k] = p->verts[k] = 0;
        vCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, p->qp, 2 * k);
    }
    if (pending)
        record_motion(c);
    p->motion = retain(p->motion);
    vCmdBeginRenderPass(c, i, s);
}
static void VKAPI_CALL draw(VkCommandBuffer c, uint32_t a, uint32_t b, uint32_t d, uint32_t e) {
    Record *p = find(c);
    if (file && p && p->n < CAP) {
        p->draws[p->n]++;
        p->verts[p->n] += a;
    }
    vCmdDraw(c, a, b, d, e);
}
static void VKAPI_CALL finish(VkCommandBuffer c) {
    vCmdEndRenderPass(c);
    Record *p = find(c);
    if (p && p->qp && p->n < CAP) {
        vCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, p->qp, 2 * p->n + 1);
        p->n++;
    }
}
/* SDL 3.4 allocates descriptor sets in pages. The first large actor
 * can require another ten pages on each in-flight command buffer.
 * Grow a small reserve between bursts, one page per quiet present.
 * Pools are unused until handed over. SDL owns them after that. */
enum { POOL_TYPES = 8, POOL_SIZES = 8, POOL_LIMIT = 48, POOL_QUOTA = 24 };
typedef struct {
    VkDescriptorPoolSize sizes[POOL_SIZES];
    VkDescriptorPoolCreateFlags flags;
    uint32_t count, requests, available;
    VkDescriptorPool ready[POOL_QUOTA];
} PoolClass;
static PoolClass classes[POOL_TYPES];
static unsigned num_classes, reserve_count;
static bool pool_pressure, reserve_failed;

static VkResult VKAPI_CALL create_pool(VkDevice d, const VkDescriptorPoolCreateInfo *info,
                                      const VkAllocationCallbacks *alloc, VkDescriptorPool *out) {
    if (alloc || info->pNext || info->maxSets != 128 || !info->poolSizeCount ||
        info->poolSizeCount > POOL_SIZES || (info->flags & ~VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT))
        return vCreateDescriptorPool(d, info, alloc, out);
    pool_pressure = true;
    unsigned n = info->poolSizeCount;
    for (unsigned j = 0; j < num_classes; ++j) {
        PoolClass *p = classes + j;
        if (p->count != n || p->flags != info->flags ||
            memcmp(p->sizes, info->pPoolSizes, n * sizeof *p->sizes)) continue;
        ++p->requests;
        if (!p->available) return vCreateDescriptorPool(d, info, alloc, out);
        *out = p->ready[--p->available];
        --reserve_count;
        return VK_SUCCESS;
    }
    VkResult r = vCreateDescriptorPool(d, info, alloc, out);
    if (r != VK_SUCCESS || num_classes == POOL_TYPES) return r;
    unsigned total = 0;
    for (unsigned i = 0; i < n; ++i) {
        if (info->pPoolSizes[i].descriptorCount > 1024) return r;
        total += info->pPoolSizes[i].descriptorCount;
    }
    if (total > 2048) return r;
    PoolClass *p = classes + num_classes++;
    p->flags = info->flags;
    p->count = n;
    p->requests = 1;
    memcpy(p->sizes, info->pPoolSizes, n * sizeof *p->sizes);
    return r;
}

static VkResult VKAPI_CALL present_pool(VkQueue q, const VkPresentInfoKHR *i) {
    VkResult r = vQueuePresentKHR(q, i);
    if (!pool_pressure && !reserve_failed && r == VK_SUCCESS && reserve_count < POOL_LIMIT) {
        /* Prefer the busiest layout per unused page, up to its quota. */
        PoolClass *p = NULL;
        for (unsigned j = 0; j < num_classes; ++j) {
            PoolClass *c = classes + j;
            if (c->requests < 8 || c->available >= POOL_QUOTA) continue;
            if (!p || (uint64_t)c->requests * (1 + p->available) >
                      (uint64_t)p->requests * (1 + c->available)) p = c;
        }
        if (p) {
            VkDescriptorPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                .maxSets = 128, .flags = p->flags, .poolSizeCount = p->count, .pPoolSizes = p->sizes};
            if (vCreateDescriptorPool(device, &ci, NULL, p->ready + p->available) == VK_SUCCESS) {
                ++p->available;
                ++reserve_count;
            } else reserve_failed = true;
        }
    }
    pool_pressure = false;
    return r;
}

static void release_pools(void) {
    for (unsigned i = 0; i < num_classes; ++i) {
        PoolClass *p = classes + i;
        while (p->available) vDestroyDescriptorPool(device, p->ready[--p->available], NULL);
    }
    memset(classes, 0, sizeof classes);
    num_classes = reserve_count = 0;
    pool_pressure = reserve_failed = false;
}


static void VKAPI_CALL destroy(VkDevice d, const VkAllocationCallbacks *a) {
    vDeviceWaitIdle(d);
    release_pools();
    for (size_t i = 0; i < used; i++)
        if (slots[i].qp) {
            collect(slots + i);
            vDestroyQueryPool(d, slots[i].qp, NULL);
        }
    drop(pages[0]);
    drop(pages[1]);
    pages[0] = pages[1] = NULL;
    for (size_t i = 0; i < used; i++)
        release_motion(slots[i].motion);
    release_spare();
    free(slots);
    slots = NULL;
    used = capacity = 0;
    if (file)
        fclose(file);
    file = NULL;
    clear_rq();
    pending = NULL;
    vDestroyDevice(d, a);
    device = VK_NULL_HANDLE;
}
static VkResult VKAPI_CALL createInst(const VkInstanceCreateInfo *c, const VkAllocationCallbacks *a,
                                      VkInstance *d) {
    VkLayerInstanceCreateInfo *t = (void *)c->pNext;
    while (t &&
           (t->sType != VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO || t->function != VK_LAYER_LINK_INFO))
        t = (void *)t->pNext;
    if (!t)
        return VK_ERROR_INITIALIZATION_FAILED;
    gi = t->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    t->u.pLayerInfo = t->u.pLayerInfo->pNext;
    VkInstanceCreateInfo ci = *c;
    VkApplicationInfo ainfo = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    if (c->pApplicationInfo) ainfo = *c->pApplicationInfo;
    if (ainfo.apiVersion < VK_API_VERSION_1_2)
        ainfo.apiVersion = VK_API_VERSION_1_2;
    ci.pApplicationInfo = &ainfo;
    c = &ci;
    VkResult r = ((PFN_vkCreateInstance)gi(NULL, "vkCreateInstance"))(c, a, d);
    if (r == VK_SUCCESS)
        instance = *d;
    return r;
}
/* Inspect the exact GPU SDL selected. A Vulkan loader or a GPU name
 * alone doesn't imply support, particularly on hybrid laptops. */
static bool supports_queries(VkPhysicalDevice p, uint32_t queue) {
    PFN_vkGetPhysicalDeviceProperties props = (PFN_vkGetPhysicalDeviceProperties)
        gi(instance, "vkGetPhysicalDeviceProperties");
    PFN_vkGetPhysicalDeviceFeatures2 features = (PFN_vkGetPhysicalDeviceFeatures2)
        gi(instance, "vkGetPhysicalDeviceFeatures2");
    PFN_vkGetPhysicalDeviceQueueFamilyProperties families = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)
        gi(instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    if (!props || !features || !families) return false;
    VkPhysicalDeviceProperties info;
    props(p, &info);
    if (info.apiVersion < VK_API_VERSION_1_2 || info.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
        return false;
    uint32_t count = 0;
    families(p, &count, NULL);
    if (queue >= count || count > 256) return false;
    VkQueueFamilyProperties queues[256];
    families(p, &count, queues);
    VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    if (queue >= count || (queues[queue].queueFlags & required) != required) return false;

    VkPhysicalDeviceRayQueryFeaturesKHR ray = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &ray};
    VkPhysicalDeviceBufferDeviceAddressFeatures addr = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, .pNext = &as};
    VkPhysicalDeviceFeatures2 f = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &addr};
    features(p, &f);
    return ray.rayQuery && as.accelerationStructure && addr.bufferDeviceAddress;
}

RQ_EXPORT int reborn_rq_ready(void) { return device != VK_NULL_HANDLE; }

static VkResult VKAPI_CALL createDev(VkPhysicalDevice p, const VkDeviceCreateInfo *c,
                                     const VkAllocationCallbacks *a, VkDevice *d) {
    VkLayerDeviceCreateInfo *t = (void *)c->pNext;
    while (t &&
           (t->sType != VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO || t->function != VK_LAYER_LINK_INFO))
        t = (void *)t->pNext;
    if (!t)
        return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr g = t->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    gd = t->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    t->u.pLayerInfo = t->u.pLayerInfo->pNext;
    if (!c->queueCreateInfoCount || !supports_queries(p, c->pQueueCreateInfos[0].queueFamilyIndex))
        return VK_ERROR_FEATURE_NOT_PRESENT;
    VkDeviceCreateInfo req = *c;
    const char *names[256];
    if (c->enabledExtensionCount > 240)
        return VK_ERROR_INITIALIZATION_FAILED;
    memcpy(names, c->ppEnabledExtensionNames, c->enabledExtensionCount * sizeof(*names));
    req.ppEnabledExtensionNames = names;
    const char *extras[] = {"VK_KHR_ray_query",
                            "VK_KHR_acceleration_structure",
                            "VK_KHR_deferred_host_operations",
                            "VK_KHR_buffer_device_address",
                            "VK_KHR_spirv_1_4",
                            "VK_KHR_shader_float_controls"};
    for (size_t i = 0; i < sizeof extras / sizeof *extras; i++) {
        uint32_t j = 0;
        while (j < req.enabledExtensionCount && strcmp(names[j], extras[i]))
            ++j;
        if (j == req.enabledExtensionCount)
            names[req.enabledExtensionCount++] = extras[i];
    }
    VkPhysicalDeviceRayQueryFeaturesKHR ray = {.sType =
                                                   VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
                                               .pNext = (void *)c->pNext,
                                               .rayQuery = VK_TRUE};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
        .pNext = &ray,
        .accelerationStructure = VK_TRUE};
    VkPhysicalDeviceBufferDeviceAddressFeatures addr = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
        .pNext = &as,
        .bufferDeviceAddress = VK_TRUE};
    req.pNext = &addr;
    family = c->pQueueCreateInfos[0].queueFamilyIndex;
    ((PFN_vkGetPhysicalDeviceMemoryProperties)gi(instance, "vkGetPhysicalDeviceMemoryProperties"))(p, &mem);
    c = &req;

    VkResult r = ((PFN_vkCreateDevice)g(instance, "vkCreateDevice"))(p, c, a, d);
    if (r != VK_SUCCESS)
        return r;
    device = *d;
#define GET(x) v##x = (PFN_vk##x)gd(*d, "vk" #x);
    OPS(GET)
    VkPhysicalDeviceProperties prop;
    ((PFN_vkGetPhysicalDeviceProperties)gi(instance, "vkGetPhysicalDeviceProperties"))(p, &prop);
    period = prop.limits.timestampPeriod;
#ifdef __linux__
    dense_trace = prop.vendorID == 0x1002 && prop.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
#endif
    if (getenv("REBORN_RQ_TIMING") && prop.limits.timestampComputeAndGraphics) {
#ifdef _WIN32
        int fd = _open("ticks.csv", _O_WRONLY | _O_CREAT | _O_EXCL | _O_TEXT, _S_IREAD | _S_IWRITE);
        if (fd >= 0 && !(file = _fdopen(fd, "w"))) _close(fd);
#else
        file = fopen("ticks.csv", "wx");
#endif
    }
    if (file) {
        // Retiring a query pool runs on the submission thread. Buffer
        // ASCII timing rows through short benchmarks and flush at teardown.
        static char rows[2 * 1024 * 1024];
        setvbuf(file, rows, _IOFBF, sizeof rows);
        fprintf(file, "monotonic_us,pass,w,h,draws,verts,us,elapsed\n");
    }
    return r;
}
static PFN_vkVoidFunction funcs(const char *n) {
#define RET(x, f)                                                                                            \
    if (!strcmp(n, "vk" #x))                                                                                 \
        return (PFN_vkVoidFunction)f;
    RET(CreateDescriptorPool, create_pool)
    RET(QueuePresentKHR, present_pool)
    RET(BeginCommandBuffer, begin)
    if (file) { RET(EndCommandBuffer, end) }
    RET(CmdBeginRenderPass, start)
    if (file) { RET(CmdEndRenderPass, finish) }
    if (file) { RET(CmdDraw, draw) }
    RET(DestroyDevice, destroy)
    return NULL;
}
static PFN_vkVoidFunction VKAPI_CALL pd(VkDevice dev, const char *n) {
    RET(GetDeviceProcAddr, pd)
    PFN_vkVoidFunction v = funcs(n);
    return v ? v : gd(dev, n);
}
static PFN_vkVoidFunction VKAPI_CALL pi(VkInstance inst, const char *n) {
    RET(GetInstanceProcAddr, pi)
    RET(GetDeviceProcAddr, pd)
    RET(CreateInstance, createInst)
    RET(CreateDevice, createDev)
    PFN_vkVoidFunction v = funcs(n);
    return v ? v : (gi ? gi(inst, n) : NULL);
}
RQ_EXPORT VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2)
        return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = pi;
    v->pfnGetDeviceProcAddr = pd;
    v->pfnGetPhysicalDeviceProcAddr = NULL;
    return VK_SUCCESS;
}
