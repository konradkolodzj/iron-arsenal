// The OpenGL 3.3 functions the realistic renderer needs, loaded at run time through GLFW
// (Windows' opengl32.dll only exports OpenGL 1.1). Include after <GLFW/glfw3.h>, in .cpp files only.
#pragma once
#include <GLFW/glfw3.h>

#include <cstddef>

#ifndef APIENTRY
#define APIENTRY
#endif

// ---- constants (those OpenGL 1.1 doesn't have)
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_RGB16F
#define GL_RGB16F 0x881B
#endif
#ifndef GL_R16F
#define GL_R16F 0x822D
#endif
#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_DEPTH_COMPONENT32F
#define GL_DEPTH_COMPONENT32F 0x8CAC
#endif
#ifndef GL_TEXTURE_COMPARE_MODE
#define GL_TEXTURE_COMPARE_MODE 0x884C
#endif
#ifndef GL_TEXTURE_COMPARE_FUNC
#define GL_TEXTURE_COMPARE_FUNC 0x884D
#endif
#ifndef GL_COMPARE_REF_TO_TEXTURE
#define GL_COMPARE_REF_TO_TEXTURE 0x884E
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_CLAMP_TO_BORDER
#define GL_CLAMP_TO_BORDER 0x812D
#endif
#ifndef GL_SRGB8_ALPHA8
#define GL_SRGB8_ALPHA8 0x8C43
#endif
#ifndef GL_SRGB8
#define GL_SRGB8 0x8C41
#endif
#ifndef GL_MULTISAMPLE
#define GL_MULTISAMPLE 0x809D
#endif
#ifndef GL_SAMPLE_ALPHA_TO_COVERAGE
#define GL_SAMPLE_ALPHA_TO_COVERAGE 0x809E
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY
#define GL_TEXTURE_MAX_ANISOTROPY 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY
#define GL_MAX_TEXTURE_MAX_ANISOTROPY 0x84FF
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_TEXTURE_BASE_LEVEL
#define GL_TEXTURE_BASE_LEVEL 0x813C
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821B
#endif
#ifndef GL_MINOR_VERSION
#define GL_MINOR_VERSION 0x821C
#endif
#ifndef GL_R11F_G11F_B10F
#define GL_R11F_G11F_B10F 0x8C3A
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD 0x8006
#endif
#ifndef GL_RGB32F
#define GL_RGB32F 0x8815
#endif

// ---- functions: return type, name, arguments
#define IA_GL_FUNCS(X)                                                                                                    \
    X(GLuint, glCreateShader, (GLenum type))                                                                              \
    X(void, glShaderSource, (GLuint s, GLsizei n, const char* const* str, const GLint* len))                             \
    X(void, glCompileShader, (GLuint s))                                                                                  \
    X(void, glGetShaderiv, (GLuint s, GLenum p, GLint* v))                                                                \
    X(void, glGetShaderInfoLog, (GLuint s, GLsizei n, GLsizei* len, char* log))                                          \
    X(void, glDeleteShader, (GLuint s))                                                                                   \
    X(GLuint, glCreateProgram, (void))                                                                                    \
    X(void, glAttachShader, (GLuint p, GLuint s))                                                                         \
    X(void, glBindAttribLocation, (GLuint p, GLuint i, const char* name))                                                \
    X(void, glLinkProgram, (GLuint p))                                                                                    \
    X(void, glGetProgramiv, (GLuint p, GLenum e, GLint* v))                                                               \
    X(void, glGetProgramInfoLog, (GLuint p, GLsizei n, GLsizei* len, char* log))                                         \
    X(void, glUseProgram, (GLuint p))                                                                                     \
    X(GLint, glGetUniformLocation, (GLuint p, const char* name))                                                         \
    X(void, glUniform1i, (GLint l, GLint v))                                                                              \
    X(void, glUniform1f, (GLint l, GLfloat v))                                                                            \
    X(void, glUniform2f, (GLint l, GLfloat a, GLfloat b))                                                                 \
    X(void, glUniform3f, (GLint l, GLfloat a, GLfloat b, GLfloat c))                                                      \
    X(void, glUniform4f, (GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d))                                           \
    X(void, glUniform3fv, (GLint l, GLsizei n, const GLfloat* v))                                                         \
    X(void, glUniform4fv, (GLint l, GLsizei n, const GLfloat* v))                                                         \
    X(void, glUniformMatrix4fv, (GLint l, GLsizei n, GLboolean t, const GLfloat* v))                                      \
    X(void, glGenBuffers, (GLsizei n, GLuint* b))                                                                         \
    X(void, glBindBuffer, (GLenum t, GLuint b))                                                                           \
    X(void, glBufferData, (GLenum t, ptrdiff_t size, const void* data, GLenum usage))                                     \
    X(void, glBufferSubData, (GLenum t, ptrdiff_t off, ptrdiff_t size, const void* data))                                 \
    X(void, glGenVertexArrays, (GLsizei n, GLuint* a))                                                                    \
    X(void, glBindVertexArray, (GLuint a))                                                                                \
    X(void, glEnableVertexAttribArray, (GLuint i))                                                                        \
    X(void, glDisableVertexAttribArray, (GLuint i))                                                                       \
    X(void, glVertexAttribPointer, (GLuint i, GLint n, GLenum t, GLboolean norm, GLsizei stride, const void* p))          \
    X(void, glGenFramebuffers, (GLsizei n, GLuint* f))                                                                    \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint* f))                                                           \
    X(void, glBindFramebuffer, (GLenum t, GLuint f))                                                                      \
    X(void, glFramebufferTexture2D, (GLenum t, GLenum a, GLenum tt, GLuint tex, GLint level))                             \
    X(GLenum, glCheckFramebufferStatus, (GLenum t))                                                                       \
    X(void, glGenRenderbuffers, (GLsizei n, GLuint* r))                                                                   \
    X(void, glDeleteRenderbuffers, (GLsizei n, const GLuint* r))                                                          \
    X(void, glBindRenderbuffer, (GLenum t, GLuint r))                                                                     \
    X(void, glRenderbufferStorageMultisample, (GLenum t, GLsizei s, GLenum f, GLsizei w, GLsizei h))                      \
    X(void, glFramebufferRenderbuffer, (GLenum t, GLenum a, GLenum rt, GLuint r))                                         \
    X(void, glBlitFramebuffer, (GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum fl)) \
    X(void, glDrawBuffers, (GLsizei n, const GLenum* b))                                                                  \
    X(void, glActiveTexture, (GLenum t))                                                                                  \
    X(void, glGenerateMipmap, (GLenum t))                                                                                 \
    X(void, glBlendFuncSeparate, (GLenum a, GLenum b, GLenum c, GLenum d))                                                \
    X(void, glBlendEquation, (GLenum m))

#define IA_GL_DECLARE(ret, name, args) typedef ret(APIENTRY* PFN_ia_##name) args; extern PFN_ia_##name ia_##name;
IA_GL_FUNCS(IA_GL_DECLARE)
#undef IA_GL_DECLARE

// the code calls them by their usual names
#define glCreateShader ia_glCreateShader
#define glShaderSource ia_glShaderSource
#define glCompileShader ia_glCompileShader
#define glGetShaderiv ia_glGetShaderiv
#define glGetShaderInfoLog ia_glGetShaderInfoLog
#define glDeleteShader ia_glDeleteShader
#define glCreateProgram ia_glCreateProgram
#define glAttachShader ia_glAttachShader
#define glBindAttribLocation ia_glBindAttribLocation
#define glLinkProgram ia_glLinkProgram
#define glGetProgramiv ia_glGetProgramiv
#define glGetProgramInfoLog ia_glGetProgramInfoLog
#define glUseProgram ia_glUseProgram
#define glGetUniformLocation ia_glGetUniformLocation
#define glUniform1i ia_glUniform1i
#define glUniform1f ia_glUniform1f
#define glUniform2f ia_glUniform2f
#define glUniform3f ia_glUniform3f
#define glUniform4f ia_glUniform4f
#define glUniform3fv ia_glUniform3fv
#define glUniform4fv ia_glUniform4fv
#define glUniformMatrix4fv ia_glUniformMatrix4fv
#define glGenBuffers ia_glGenBuffers
#define glBindBuffer ia_glBindBuffer
#define glBufferData ia_glBufferData
#define glBufferSubData ia_glBufferSubData
#define glGenVertexArrays ia_glGenVertexArrays
#define glBindVertexArray ia_glBindVertexArray
#define glEnableVertexAttribArray ia_glEnableVertexAttribArray
#define glDisableVertexAttribArray ia_glDisableVertexAttribArray
#define glVertexAttribPointer ia_glVertexAttribPointer
#define glGenFramebuffers ia_glGenFramebuffers
#define glDeleteFramebuffers ia_glDeleteFramebuffers
#define glBindFramebuffer ia_glBindFramebuffer
#define glFramebufferTexture2D ia_glFramebufferTexture2D
#define glCheckFramebufferStatus ia_glCheckFramebufferStatus
#define glGenRenderbuffers ia_glGenRenderbuffers
#define glDeleteRenderbuffers ia_glDeleteRenderbuffers
#define glBindRenderbuffer ia_glBindRenderbuffer
#define glRenderbufferStorageMultisample ia_glRenderbufferStorageMultisample
#define glFramebufferRenderbuffer ia_glFramebufferRenderbuffer
#define glBlitFramebuffer ia_glBlitFramebuffer
#define glDrawBuffers ia_glDrawBuffers
#define glActiveTexture ia_glActiveTexture
#define glGenerateMipmap ia_glGenerateMipmap
#define glBlendFuncSeparate ia_glBlendFuncSeparate
#define glBlendEquation ia_glBlendEquation

// loads every function above; false if the driver lacks one (the game then keeps the classic renderer)
bool loadGL3();
