#include "Buffer.hpp"

using namespace geode::prelude;

Buffer::~Buffer() {
    if (shouldMap) {
        bindAs(GL_COPY_WRITE_BUFFER);
        glUnmapBuffer(GL_COPY_WRITE_BUFFER);
        glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
    } else
        delete[] mappedData;
    glDeleteBuffers(1, &id);
}

void Buffer::read(void* data, usize size, usize offset) {
    assert(data != nullptr);
    assert((offset + size) <= this->size);

    // GL_COPY_WRITE_BUFFER is never used by cocos, so binding to it doesn't
    // disturb anything and there's no need to query (glGet*) and restore.
    glBindBuffer(GL_COPY_WRITE_BUFFER, id);
    glGetBufferSubData(GL_COPY_WRITE_BUFFER, offset, size, data);
}

void Buffer::write(void* data, usize size, usize offset) {
    assert(data != nullptr);
    assert((offset + size) <= this->size);

    glBindBuffer(GL_COPY_WRITE_BUFFER, id);
    glBufferSubData(GL_COPY_WRITE_BUFFER, offset, size, data);
}

void* Buffer::map(i32 type) {
    if (mappedData) return nullptr;

    if (shouldMap) {
        bindAs(GL_COPY_WRITE_BUFFER);
        mappedData = (u8*)glMapBuffer(GL_COPY_WRITE_BUFFER, type);
    } else {
        mappedData = new u8[size];
    }
    return mappedData;
}

void Buffer::unmap() {
    if (!mappedData) return;

    if (shouldMap) {
        bindAs(GL_COPY_WRITE_BUFFER);
        glUnmapBuffer(GL_COPY_WRITE_BUFFER);
    } else {
        delete[] mappedData;
    }
    mappedData = nullptr;
}

void Buffer::flush(usize offset, usize size) {
    if (!mappedData) return;

    if (shouldMap) {
        bindAs(GL_COPY_WRITE_BUFFER);
        glFlushMappedBufferRange(GL_COPY_WRITE_BUFFER, offset, size);
    } else {
        write(mappedData + offset, size, offset);
    }
}

UPtr<Buffer> Buffer::create(const char* name, usize size, GLenum usage) {
    u32 buffer;
    glGenBuffers(1, &buffer);

    glObjectLabel(GL_BUFFER, buffer, strlen(name), name);

    glBindBuffer(GL_COPY_WRITE_BUFFER, buffer);
    glBufferData(GL_COPY_WRITE_BUFFER, size, NULL, usage);

    auto ret = std::make_unique<Buffer>();
    ret->name = name;
    ret->id = buffer;
    ret->size = size;
    ret->shouldMap = false;//Mod::get()->getSettingValue<bool>("use_mapped_buffers");

    return ret;
}