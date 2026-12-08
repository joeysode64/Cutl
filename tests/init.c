#include "cutl.h"
#include "test.h"

int main()
{
    CuContextCreateInfo contextCreateInfo = CU_DEFAULT_CONTEXT_CREATE_INFO;
    contextCreateInfo.pInstanceExtensions = (const char*[]){"VK_EXT_headless_surface"};
    contextCreateInfo.nInstanceExtensions = 1;
    query(cu_context_init(&contextCreateInfo));

    CuRenderer renderer = {};
    query(cu_renderer_create(&renderer, &CU_DEFAULT_RENDERER_CREATE_INFO, nullptr));

    cu_context_wait_for_idle();
    cu_renderer_destroy(&renderer);
    cu_context_terminate();

    success();
}
