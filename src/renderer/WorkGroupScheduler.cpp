#include "WorkGroupScheduler.hpp"
#include <limits>
#include "Renderer.hpp"
#include "../cl.hpp"

void SortedObjectBatch::generateBuffers() {
    if (haveBuffersBeenCreated)
        return;
    
    spriteRemapBuffer = Buffer::createStaticDraw(
        "SpriteRemapBuffer",
        inputSpriteIndicies.data(),
        inputSpriteIndicies.size() * sizeof(u32)
    );

    if (!spriteRemapBuffer)
        return;

    workGroupBuffer = Buffer::createStaticDraw(
        "WorkGroupBuffer",
        workGroups.data(),
        workGroups.size() * sizeof(WorkGroup)
    );

    if (!workGroupBuffer)
        return;

    drawCommandBuffer = Buffer::createGPUExclusive(
        "DrawCommandBuffer",
        workGroups.size() * sizeof(DrawCommand)
    );

    if (!drawCommandBuffer)
        return; // FIXME: Make sure that this shows an error and exits the level

    drawCommandBuffer->write(drawCommands.data(), drawCommandBuffer->getSize());

    compactDrawCommandBuffer = Buffer::createGPUExclusive(
        "CompactDrawCommandBuffer",
        workGroups.size() * sizeof(DrawCommand)
    );
    if (compactDrawCommandBuffer && !drawCommands.empty())
        compactDrawCommandBuffer->write(drawCommands.data(), compactDrawCommandBuffer->getSize());

    layerCount = (u32)layerRanges.size();
    layerRangeBuffer = Buffer::createStaticDraw(
        "LayerRangeBuffer",
        layerRanges.data(),
        layerRanges.size() * sizeof(glm::uvec2)
    );

    std::vector<u32> zeroCounts(layerRanges.size(), 0);
    drawCountBuffer = Buffer::createGPUExclusive("DrawCountBuffer", zeroCounts.size() * sizeof(u32));
    if (drawCountBuffer && !zeroCounts.empty())
        drawCountBuffer->write(zeroCounts.data(), drawCountBuffer->getSize());

    preCulledSpritesBuffer->flushAllAndUnmap();

    inputSpriteIndicies.clear();
    workGroups.clear();
    drawCommands.clear();
    layerRanges.clear();

    haveBuffersBeenCreated = true;
}

void SortedObjectBatch::bindBuffers() {
    if (!haveBuffersBeenCreated)
        generateBuffers();

    spriteRemapBuffer->bindAsStorageBuffer(SPRITE_REMAP_BUFFER_BINDING);
    workGroupBuffer->bindAsStorageBuffer(WORK_GROUP_BUFFER_BINDING);
    drawCommandBuffer->bindAsStorageBuffer(DRAW_COMMAND_BUFFER_BINDING);
    preCulledSpritesBuffer->bind();
}

void SortedObjectBatch::bindCompactionBuffers() {
    drawCommandBuffer->bindAsStorageBuffer(0);
    compactDrawCommandBuffer->bindAsStorageBuffer(1);
    layerRangeBuffer->bindAsStorageBuffer(2);
    drawCountBuffer->bindAsStorageBuffer(3);
}

WorkGroupScheduler::WorkGroupScheduler() {
    // Work groups now have a fixed size (one sprite per shader invocation),
    // so the GPU core count is no longer needed.
}

WorkGroupScheduler::~WorkGroupScheduler() {
    // Members are destroyed in reverse order of declaration, so without this
    // `finishedGenerationJobs`, `sortedBatchesPerBlendStates` and `mutex` are
    // freed BEFORE `currentGenerationJobs` (whose destructors join the
    // threads). A job still running when the level closes then locks a
    // destroyed mutex and writes into freed maps: a use-after-free crash
    // that depends on thread timing.
    waitForJobs();

    if (thread.joinable())
        thread.join();
}

void WorkGroupScheduler::addSprite(
    GameObject* object,
    cocos2d::CCSprite* sprite,
    SpriteType type,
    u32 inputSpriteIndex,
    u32 triCount
) {
    spriteEntries.push_back({
        .zOrder = object->getObjectZOrder(),
        .entryIndex = (u32)spriteEntries.size(),
        .zLayer = object->getObjectZLayer(),
        .spriteSheet = ObjectUtils::getSpritesheetOfObject(object, type),
        .type = type,
        .isDetailSpriteInFront = object->m_colorZLayerRelated,
        .hasDetailSprite = !!object->m_colorSprite,
        .colorChannelId = (u16)ObjectUtils::getSpriteColorChannel(type, object, sprite),
        .otherColorChannelId = (type == SpriteType::BASE) ? (u16)object->m_activeDetailColorID : (u16)object->m_activeMainColorID,
        .inputSpriteIndex = inputSpriteIndex,
        .triCount = triCount,
        .groupCombinationIndex = Renderer::get()->getGroupManager().getGroupCombinationIndexForObject(object),
        .startPosition = ccPointToGLM(object->m_startPosition),
        .cullingCombinationIndex = Renderer::get()->getGroupManager().getFirstGroupIndexOfTransformIndex(
            Renderer::get()->getGroupManager().getTransformCombinationIndexForObject(object)
        ),
        .object = object
    });
}

SortedObjectBatch* WorkGroupScheduler::fetchSortedBatchForBlendStates(const ColorChannelBlendStates& blendStates) {
    cleanUpFinishedJobs();
    
    {
        std::scoped_lock lock(mutex);
        if (sortedBatchesPerBlendStates.contains(blendStates))
            return sortedBatchesPerBlendStates[blendStates].get();
    }

    addGenerationJob(blendStates);
    return nullptr;
}

void WorkGroupScheduler::cleanUpFinishedJobs() {
    std::scoped_lock lock(mutex);

    while (!finishedGenerationJobs.empty()) {
        GenerationJob* job = *finishedGenerationJobs.begin();
        finishedGenerationJobs.erase(job);

        for (auto it = currentGenerationJobs.begin(); it != currentGenerationJobs.end(); it++) {
            if (it->second.get() == job) {
                currentGenerationJobs.erase(it);
                break;
            }
        }
    }
}

void WorkGroupScheduler::addGenerationJob(const ColorChannelBlendStates& blendStates) {
    std::scoped_lock lock(mutex);
    if (currentGenerationJobs.contains(blendStates))
        return;

    auto job = std::make_unique<GenerationJob>(*this);

    job->blendStates = blendStates;
    job->preCulledSprites = PreCulledSprite::Buffer::create(spriteEntries.size(), GL_STATIC_DRAW);
    job->maxWorkGroupCount = maxWorkGroupCount;

    job->thread = std::thread(&GenerationJob::generateSortedBatchForBlendStates, job.get());

    currentGenerationJobs[blendStates] = std::move(job);
}

LayerKey WorkGroupScheduler::SpriteEntry::getFullLayerKey(const ColorChannelBlendStates& blendingStates) const {
    auto zLayerOut = zLayer;

    auto isColorChannelBlending      = blendingStates[colorChannelId];
    auto isOtherColorChannelBlending = blendingStates[otherColorChannelId];

    if (spriteSheet != SpriteSheet::PARTICLE && isColorChannelBlending != isOtherColorChannelBlending) {
        if (
            type == SpriteType::BASE &&
            hasDetailSprite &&
            isColorChannelBlending &&
            !isDetailSpriteInFront
        ) {
            zLayerOut = (ZLayer)((int)zLayerOut + 1);
        } else if (type == SpriteType::DETAIL && isColorChannelBlending && isDetailSpriteInFront) {
            zLayerOut = (ZLayer)((int)zLayerOut + 1);
        }
    }

    return { zLayerOut, spriteSheet, isColorChannelBlending };
}

void WorkGroupScheduler::GenerationJob::generateSortedBatchForBlendStates() {
    usize spriteCount;
    {
        std::scoped_lock lock(scheduler.mutex);
        spriteCount = scheduler.spriteEntries.size();
        loadSprites(scheduler.spriteEntries);

        if (spriteCount <= 0) {
            scheduler.sortedBatchesPerBlendStates[blendStates] = nullptr;
            scheduler.finishedGenerationJobs.insert(this);
            return;
        }
    }

    for (auto& [key, layer] : sortedSpriteLayers) {
        std::sort(layer.begin(), layer.end(), [](const SpriteEntry* a, const SpriteEntry* b) {
            if (a->zOrder == b->zOrder) return a->entryIndex < b->entryIndex;
            return a->zOrder < b->zOrder;
        });
    }

    inputSpriteIndicies.clear();
    inputSpriteIndicies.reserve(spriteCount);

    // Each work group holds up to CULLING_WORK_GROUP_SIZE sprites of one layer.
    u32 approxSpritesPerWorkGroup = CULLING_WORK_GROUP_SIZE;

    workGroups.clear();
    workGroups.reserve(spriteCount / CULLING_WORK_GROUP_SIZE + sortedSpriteLayers.size() + 1);

    currentSpriteIndex = 0;

    u32 outIndex = 0;
    std::map<LayerKey, WorkGroupRange> workGroupRangePerLayerKey;
    std::vector<glm::uvec2> layerRanges;

    for (auto& [key, layer] : sortedSpriteLayers) {
        // log::info("Process layer: {}", key.toString());
        u32 workGroupStartIndex = workGroups.size();
        generateWorkGroupsForLayer(key, approxSpritesPerWorkGroup, outIndex);
        u32 workGroupEndIndex = workGroups.size();

        workGroupRangePerLayerKey[key] = {
            .offset = workGroupStartIndex,
            .count  = workGroupEndIndex - workGroupStartIndex,
            .layerIndex = (u32)layerRanges.size()
        };
        layerRanges.push_back({ workGroupStartIndex, workGroupEndIndex - workGroupStartIndex });

        // log::info("Layer processed {}: (index={}, size={})", key.toString(), workGroupStartIndex, workGroupEndIndex - workGroupStartIndex);
    }

    std::vector<DrawCommand> drawCommands;
    drawCommands.resize(workGroups.size());

    for (usize i = 0; i < workGroups.size(); i++) {
        drawCommands[i].baseInstance  = 0;
        drawCommands[i].instanceCount = 1;
        drawCommands[i].first = workGroups[i].culledIndexBufferOutputIndex * 3;
    }

    usize totalSize = inputSpriteIndicies.size() * sizeof(u32) +
                      workGroups.size() * sizeof(WorkGroup) +
                      drawCommands.size() * sizeof(DrawCommand) +
                      preCulledSprites->getByteSize();

    log::info("Generated SortedObjectBatch: workGroupCount={}, vramUsage={}", workGroups.size(), byteSizeToString(totalSize));

    auto sortedBatch = std::make_unique<SortedObjectBatch>();

    sortedBatch->workGroupCount = (u32)workGroups.size();
    sortedBatch->workGroupRangePerLayerKey = std::move(workGroupRangePerLayerKey);
    sortedBatch->haveBuffersBeenCreated = false; // Buffers can only be created on the main thread!
    sortedBatch->inputSpriteIndicies = std::move(inputSpriteIndicies);
    sortedBatch->workGroups = std::move(workGroups);
    sortedBatch->drawCommands = std::move(drawCommands);
    sortedBatch->layerRanges = std::move(layerRanges);
    sortedBatch->preCulledSpritesBuffer = std::move(preCulledSprites);

    {
        std::scoped_lock lock(scheduler.mutex);

        scheduler.sortedBatchesPerBlendStates[blendStates] = std::move(sortedBatch);
        scheduler.finishedGenerationJobs.insert(this);
    }
}

void WorkGroupScheduler::GenerationJob::loadSprites(const std::vector<SpriteEntry>& sprites) {
    sortedSpriteLayers.clear();

    for (auto& sprite : sprites) {
        auto key = sprite.getFullLayerKey(blendStates);
        sortedSpriteLayers[key].push_back(&sprite);
    }
}

void WorkGroupScheduler::GenerationJob::generateWorkGroupsForLayer(
    LayerKey layerKey,
    u32 spritesPerWorkGroup,
    u32& culledIndexBufferOutputIndex
) {
    assert(spritesPerWorkGroup > 0);

    const auto& sprites = sortedSpriteLayers[layerKey];

    u32 i = 0;
    while (i < sprites.size()) {
        u32 spritesToAdd = spritesPerWorkGroup;

        u32 culledOutputIndex = culledIndexBufferOutputIndex;
        u32 startIndex = inputSpriteIndicies.size();

        glm::vec2 boundsMin( std::numeric_limits<float>::max());
        glm::vec2 boundsMax(-std::numeric_limits<float>::max());
        u32 sharedCombination = sprites[i]->cullingCombinationIndex;

        while (spritesToAdd > 0 && i < sprites.size()) {
            auto sprite = sprites[i];
            inputSpriteIndicies.push_back(sprite->inputSpriteIndex);
            culledIndexBufferOutputIndex += sprite->triCount;

            // log::info("sprite {}", sprite->colorChannelId);

            (*preCulledSprites)[currentSpriteIndex].groupCombinationIndex = sprite->groupCombinationIndex;
            (*preCulledSprites)[currentSpriteIndex].startPosition = sprite->startPosition;

            boundsMin = glm::min(boundsMin, sprite->startPosition);
            boundsMax = glm::max(boundsMax, sprite->startPosition);
            if (sprite->cullingCombinationIndex != sharedCombination)
                sharedCombination = WORK_GROUP_MIXED_COMBINATIONS;

            currentSpriteIndex++;
            spritesToAdd--;
            i++;
        }

        u32 endIndex = inputSpriteIndicies.size();

        // log::info("  - Work group {} = (index={}, count={}), {}", workGroups.size(), startIndex, endIndex - startIndex, culledOutputIndex);

        WorkGroup workGroup {};
        workGroup.inputSpriteStart = startIndex;
        workGroup.inputSpriteEnd   = endIndex;
        workGroup.culledIndexBufferOutputIndex = culledOutputIndex;
        workGroup.groupCombinationIndex = sharedCombination;
        workGroup.startPositionMin = boundsMin;
        workGroup.startPositionMax = boundsMax;
        workGroups.push_back(workGroup);
    }
}