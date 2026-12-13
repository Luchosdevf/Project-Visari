/* Included by rsx_vulkan_backend.c after loading declarations. Vulkan owns
 * synchronization of the cache (no EXTERNALLY_SYNCHRONIZED flag). */
#include <unistd.h>
#include <time.h>

enum { VK_CACHE_MAX = 128 << 20 };
static struct {
    VkPipelineCache handle;
    char path[4096];
    pthread_t thread;
    int started, stop, dirty;
} vk_disk;
static pthread_mutex_t cache_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cache_cv = PTHREAD_COND_INITIALIZER;

static VkPipelineCache vk_pipeline_cache(void)
{
    if (vk_disk.handle) __atomic_store_n(&vk_disk.dirty, 1, __ATOMIC_RELEASE);
    return vk_disk.handle;
}

static uint64_t cache_checksum(const unsigned char* data, size_t n)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < n; ++i)
        hash = (hash ^ data[i]) * UINT64_C(1099511628211);
    return hash;
}

static void vk_cache_save(void)
{
    if (!__atomic_exchange_n(&vk_disk.dirty, 0, __ATOMIC_ACQ_REL)) return;
    size_t n = 0;
    if (pvkGetPipelineCacheData(s_vk.device, vk_disk.handle, &n, NULL) != VK_SUCCESS ||
        n <= sizeof(VkPipelineCacheHeaderVersionOne) || n > VK_CACHE_MAX) return;
    unsigned char* data = malloc(n);
    if (!data) return;
    int ok = 0;
    if (pvkGetPipelineCacheData(s_vk.device, vk_disk.handle, &n, data) == VK_SUCCESS) {
        char tmp[sizeof vk_disk.path + 16];
        snprintf(tmp, sizeof tmp, "%s.XXXXXX", vk_disk.path);
        int fd = mkstemp(tmp);
        if (fd >= 0) {
            FILE* f = fdopen(fd, "wb");
            if (f) {
                const uint64_t hash = cache_checksum(data, n);
                int written = fwrite(&hash, sizeof hash, 1, f) == 1 && fwrite(data, 1, n, f) == n;
                ok = !fclose(f) && written && !rename(tmp, vk_disk.path);
            } else close(fd);
            if (!ok) unlink(tmp);
        }
    }
    if (!ok) __atomic_store_n(&vk_disk.dirty, 1, __ATOMIC_RELEASE);
    free(data);
}

/* The guest can run indefinitely or be terminated without shutdown. Periodic
 * snapshots avoid file IO on the FIFO and presentation threads. */
static void* vk_cache_writer(void* arg)
{
    (void)arg;
    pthread_mutex_lock(&cache_mu);
    while (!vk_disk.stop) {
        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += 15;
        pthread_cond_timedwait(&cache_cv, &cache_mu, &deadline);
        pthread_mutex_unlock(&cache_mu);
        vk_cache_save();
        pthread_mutex_lock(&cache_mu);
    }
    pthread_mutex_unlock(&cache_mu);
    return NULL;
}

static void vk_cache_open(void)
{
    const char* dir = getenv("PS3RECOMP_SPIRV_CACHE");
    const char* option = getenv("PS3RECOMP_VK_PIPELINE_CACHE");
    if (!dir || !*dir || (option && !strcmp(option, "0"))) return;
    VkPhysicalDeviceProperties gpu;
    pvkGetPhysicalDeviceProperties(s_vk.phys, &gpu);
    char uuid[VK_UUID_SIZE * 2 + 1];
    for (unsigned i = 0; i < VK_UUID_SIZE; ++i)
        snprintf(uuid + 2*i, 3, "%02x", gpu.pipelineCacheUUID[i]);
    int len = snprintf(vk_disk.path, sizeof vk_disk.path, "%s/vk-%x-%x-%x-%s.bin",
                       dir, gpu.vendorID, gpu.deviceID, gpu.driverVersion, uuid);
    if (len < 0 || (size_t)len >= sizeof vk_disk.path) return;
    VkPipelineCacheCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    FILE* f = fopen(vk_disk.path, "rb");
    void* data = NULL;
    if (f) {
        uint64_t hash;
        long size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
        rewind(f);
        if (size > (long)(sizeof hash + sizeof(VkPipelineCacheHeaderVersionOne)) &&
            size <= VK_CACHE_MAX + (long)sizeof hash) {
            size_t n = (size_t)size - sizeof hash;
            data = malloc(n);
            const VkPipelineCacheHeaderVersionOne* h = data;
            if (data && fread(&hash, sizeof hash, 1, f) && fread(data, 1, n, f) == n &&
                h->headerSize == sizeof *h && h->headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
                h->vendorID == gpu.vendorID && h->deviceID == gpu.deviceID &&
                !memcmp(h->pipelineCacheUUID, gpu.pipelineCacheUUID, VK_UUID_SIZE) &&
                cache_checksum(data, n) == hash) {
                ci.initialDataSize = n;
                ci.pInitialData = data;
            }
        }
        fclose(f);
    }
    VkResult result = pvkCreatePipelineCache(s_vk.device, &ci, NULL, &vk_disk.handle);
    if (result != VK_SUCCESS && ci.initialDataSize) {
        ci.initialDataSize = 0;
        ci.pInitialData = NULL;
        result = pvkCreatePipelineCache(s_vk.device, &ci, NULL, &vk_disk.handle);
    }
    free(data);
    if (result != VK_SUCCESS) { vk_disk.handle = VK_NULL_HANDLE; return; }
    VK_LOG("pipeline cache: %zu bytes loaded\n", ci.initialDataSize);
    vk_disk.started = !pthread_create(&vk_disk.thread, NULL, vk_cache_writer, NULL);
}

static void vk_cache_close(void)
{
    if (!vk_disk.handle) return;
    if (vk_disk.started) {
        pthread_mutex_lock(&cache_mu);
        vk_disk.stop = 1;
        pthread_cond_signal(&cache_cv);
        pthread_mutex_unlock(&cache_mu);
        pthread_join(vk_disk.thread, NULL);
    }
    vk_cache_save();
    pvkDestroyPipelineCache(s_vk.device, vk_disk.handle, NULL);
    memset(&vk_disk, 0, sizeof vk_disk);
}
