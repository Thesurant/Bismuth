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

// Value of WorkGroup::groupCombinationIndex when its sprites don't all share
// one group combination. Such work groups can't be skipped as a whole.
#define WORK_GROUP_MIXED_COMBINATIONS 0xffffffffu

// Sprites further than this outside the camera are culled.
#define CULLING_SCREEN_MARGIN 100.0

struct WorkGroup {
    uint inputSpriteStart;
    uint inputSpriteEnd;
    // This tells the compute shader where to output the indicies in the culled index buffer
    uint culledIndexBufferOutputIndex;
    // A group combination whose position transform every sprite in this work
    // group shares (sprites that are moved/rotated/scaled by the same
    // triggers always have identical transforms), or
    // WORK_GROUP_MIXED_COMBINATIONS
    uint groupCombinationIndex;
    // Bounding box of the sprites' start positions. With the shared group
    // combination's transform applied, it lets the shader cull the whole
    // work group with one test.
    vec2 startPositionMin;
    vec2 startPositionMax;
};

STORAGE_BUFFER(WORK_GROUP_BUFFER_BINDING) WorkGroupBuffer {
    WorkGroup u_workGroups[CPP_ONLY(0)];
};