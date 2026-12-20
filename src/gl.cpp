#define GLAD_API_CALL
#include "gl.hpp"
#include <Geode/loader/Log.hpp>

struct CastableFuncPtr {
    void* ptr;

    template <typename T>
    operator T() {
        return (T)ptr;
    }
};

static bool loaded = false;

inline void* glGetProcAddressRaw(const char* name) {
    return (void*)wglGetProcAddress(name);
}

inline CastableFuncPtr glGetProcAddress(const char* name) {
    return (CastableFuncPtr)glGetProcAddressRaw(name);
}

bool hasLoadedNewerOpenGLFunctions() {
    return loaded;
}

bool loadNewerOpenGLFunctions() {
    glMultiDrawElementsIndirect = glGetProcAddress("glMultiDrawElementsIndirect");
    glMultiDrawArraysIndirect = glGetProcAddress("glMultiDrawArraysIndirect");
    glDispatchCompute = glGetProcAddress("glDispatchCompute");
    glSpecializeShader = glGetProcAddress("glSpecializeShader");
    glGetProgramResourceIndex = glGetProcAddress("glGetProgramResourceIndex");
    glShaderStorageBlockBinding = glGetProcAddress("glShaderStorageBlockBinding");

    loaded = true;

    struct Required { const char* name; void* ptr; };
    const Required required[] = {
        { "glMultiDrawArraysIndirect",   (void*)glMultiDrawArraysIndirect },
        { "glDispatchCompute",           (void*)glDispatchCompute },
        { "glGetProgramResourceIndex",   (void*)glGetProgramResourceIndex },
        { "glShaderStorageBlockBinding", (void*)glShaderStorageBlockBinding },
        { "glMemoryBarrier",             (void*)glMemoryBarrier },
        { "glBindBufferBase",            (void*)glBindBufferBase },
    };

    bool ok = true;
    for (auto& fn : required) {
        if (!fn.ptr) {
            geode::log::error("Missing OpenGL function: {}", fn.name);
            ok = false;
        }
    }
    return ok;
}

static int storedVAO;

void storeVAO() {
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &storedVAO);
}

void restoreVAO() {
    glBindVertexArray(storedVAO);
}