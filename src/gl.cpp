#define GLAD_API_CALL
#include "gl.hpp"
#include <Geode/loader/Log.hpp>
#include "common.hpp"
#include <cstring>

struct CastableFuncPtr {
    void* ptr;

    template <typename T>
    operator T() {
        return (T)ptr;
    }
};

static bool loaded = false;
static bool indirectCountSupported = false;

static bool hasGLExtension(const char* name) {
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint i = 0; i < count; i++) {
        auto ext = (const char*)glGetStringi(GL_EXTENSIONS, i);
        if (ext && strcmp(ext, name) == 0)
            return true;
    }
    return false;
}

bool hasIndirectCountSupport() {
    return indirectCountSupported;
}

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

    // Optional. Some drivers return non-NULL for functions they don't support,
    // so also check the version or extension string.
    glMultiDrawArraysIndirectCount = glGetProcAddress("glMultiDrawArraysIndirectCount");
    if (!glMultiDrawArraysIndirectCount)
        glMultiDrawArraysIndirectCount = glGetProcAddress("glMultiDrawArraysIndirectCountARB");
    indirectCountSupported = glMultiDrawArraysIndirectCount &&
        (isOpenGLAtLeastVersion(4, 6) || hasGLExtension("GL_ARB_indirect_parameters"));
    geode::log::info("Indirect count draws: {}", indirectCountSupported ? "supported" : "not supported");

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