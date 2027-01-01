int pocketnt_vulkan_run(int socket_fd, int memory_fd);

extern "C" __attribute__((visibility("default"))) int PntOhosVulkanRun(int socket_fd, int memory_fd)
{
    return pocketnt_vulkan_run(socket_fd, memory_fd);
}
