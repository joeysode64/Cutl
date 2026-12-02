#include "buffer.h"
#include "cutl.h"
#include "task.h"
#include "test.h"

#include <stdint.h>
#include <vulkan/vulkan_core.h>

#define N 64

int main()
{
    query(cu_context_init(&CU_DEFAULT_CONTEXT_CREATE_INFO));

    const CuPipelineLayoutCreateInfo pipelineLayoutCreateInfo = {
        .pushConstantSize = sizeof(VkDeviceAddress),
    };
    CuPipelineLayout pipelineLayout = {};
    query(cu_pipeline_layout_create(&pipelineLayout, &pipelineLayoutCreateInfo));

    CuSpirV comp = {};
    query(cu_spirv_read_from_file(&comp, "tests/shaders/compute.comp.spv"));

    CuComputePipeline computePipeline = {};
    query(cu_compute_pipeline_create(&computePipeline, pipelineLayout, comp.data, comp.n));
    cu_spirv_destroy(&comp);

    CuReadbackBuffer buffer = {};
    query(cu_readback_buffer_create(
        &buffer,
        N * sizeof(float),
        CU_DEDICATED_ALLOCATOR_MODE));
    void* pData = cu_buffer_get_data(&buffer);
    VkDeviceAddress address = cu_buffer_get_address(&buffer);

    float* values = (float*)pData;
    for (int i = 0; i < N; i++) {
        values[i] = (float)i;
    }

    CuTask task = {};
    query(cu_task_create(&task));

    query(cu_task_begin(&task));
    const VkCommandBuffer commandBuffer = cu_task_get_command_buffer(&task);
    cu_cmd_bind_compute_pipeline(cu_task_get_command_buffer(&task), computePipeline);
    cu_cmd_write_push_constants(
        commandBuffer, pipelineLayout, &address, sizeof(address), 0);
    cu_cmd_dispatch(commandBuffer, 1, 1, 1);
    query(cu_task_submit(&task));

    cu_task_await(&task, 2'000'000'000);

    for (int i = 0; i < N; i++) {
        const float expected = (float)i * 2.0F;
        expect(
            values[i] == expected, " At index %i: expected %f, found %f\n", i, expected, values[i]);
    }

    cu_context_wait_for_idle();
    cu_task_destroy(&task);
    cu_readback_buffer_destroy(&buffer, CU_DEDICATED_ALLOCATOR_MODE);
    cu_compute_pipeline_destroy(computePipeline);
    cu_pipeline_layout_destroy(pipelineLayout);
    cu_context_terminate();

    success();
}
