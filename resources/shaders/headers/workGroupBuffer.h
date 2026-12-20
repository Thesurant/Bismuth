/*
    This contains the info for a single invocation of the
    object culling compute shader. It tells the shader
    which input sprites to process. The input sprites
    can be found inside the input sprite buffer.
*/
// Sprites per culling work group. One shader invocation handles one sprite,
// so this must match the shader's local_size_x. 64 fills a full AMD wave or
// two NVIDIA warps.
#define CULLING_WORK_GROUP_SIZE 64

struct WorkGroup {
    uint inputSpriteStart;
    uint inputSpriteEnd;
    // This tells the compute shader where to output the indicies in the culled index buffer
    uint culledIndexBufferOutputIndex;
};

STORAGE_BUFFER(WORK_GROUP_BUFFER_BINDING) WorkGroupBuffer {
    WorkGroup u_workGroups[CPP_ONLY(0)];
};