// GL_SUPPORT.H
// Cross-platform OpenGL ES 3.0 / desktop OpenGL 3.3+ core header and loader.
// Adapted from Cro-Mag Rally's ogl_gl.h.
// This file is part of Bugdom. https://github.com/jorio/bugdom

#pragma once

#include <SDL3/SDL.h>

#if defined(__ANDROID__) || defined(__IOS__) || defined(__TVOS__) || defined(BUGDOM_USE_GLES3)
	#define BUGDOM_GLES3 1
#else
	#define BUGDOM_GLES3 0
#endif

#if BUGDOM_GLES3
	#define BUGDOM_USE_GL_LOADER 0
	#if defined(BUGDOM_IOS_ANGLE)
		#include <GLES3/gl3.h>
	#elif defined(__IOS__) || defined(__TVOS__)
		#include <OpenGLES/ES3/gl.h>
	#else
		#include <GLES3/gl3.h>
	#endif
#elif defined(__APPLE__)
	#define BUGDOM_USE_GL_LOADER 0
	#include <OpenGL/gl3.h>
#else
	#define BUGDOM_USE_GL_LOADER 1
	#include <SDL3/SDL_opengl.h>
#endif

// Legacy OpenGL pixel-format enums. Game code uses these to *describe* the layout
// of its CPU-side pixel buffers (QD3D pixmaps, terrain tiles); the renderer
// converts them to RGBA8 before uploading. OpenGL ES 3.0 headers omit them, so
// define the exact Khronos values here.
#ifndef GL_BGR
#define GL_BGR								0x80E0
#endif
#ifndef GL_BGRA
#define GL_BGRA								0x80E1
#endif
#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT							0x80E1
#endif
#ifndef GL_UNSIGNED_SHORT_1_5_5_5_REV
#define GL_UNSIGNED_SHORT_1_5_5_5_REV		0x8366
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
#define GL_UNSIGNED_INT_8_8_8_8_REV			0x8367
#endif

#if BUGDOM_USE_GL_LOADER

// GL 1.2 - 3.3 core entry points loaded through SDL_GL_GetProcAddress. Windows'
// opengl32.dll only exports GL 1.1; Linux uses the same path for GLX/EGL portability.
#define BUGDOM_GL_PROC_LIST(X)													\
	X(PFNGLACTIVETEXTUREPROC,				glActiveTexture)					\
	X(PFNGLGENBUFFERSPROC,					glGenBuffers)						\
	X(PFNGLDELETEBUFFERSPROC,				glDeleteBuffers)					\
	X(PFNGLBINDBUFFERPROC,					glBindBuffer)						\
	X(PFNGLBUFFERDATAPROC,					glBufferData)						\
	X(PFNGLBUFFERSUBDATAPROC,				glBufferSubData)					\
	X(PFNGLGENVERTEXARRAYSPROC,				glGenVertexArrays)					\
	X(PFNGLDELETEVERTEXARRAYSPROC,			glDeleteVertexArrays)				\
	X(PFNGLBINDVERTEXARRAYPROC,				glBindVertexArray)					\
	X(PFNGLENABLEVERTEXATTRIBARRAYPROC,		glEnableVertexAttribArray)			\
	X(PFNGLDISABLEVERTEXATTRIBARRAYPROC,	glDisableVertexAttribArray)			\
	X(PFNGLVERTEXATTRIBPOINTERPROC,			glVertexAttribPointer)				\
	X(PFNGLVERTEXATTRIB2FPROC,				glVertexAttrib2f)					\
	X(PFNGLVERTEXATTRIB3FPROC,				glVertexAttrib3f)					\
	X(PFNGLVERTEXATTRIB4FPROC,				glVertexAttrib4f)					\
	X(PFNGLCREATESHADERPROC,				glCreateShader)						\
	X(PFNGLDELETESHADERPROC,				glDeleteShader)						\
	X(PFNGLSHADERSOURCEPROC,				glShaderSource)						\
	X(PFNGLCOMPILESHADERPROC,				glCompileShader)					\
	X(PFNGLGETSHADERIVPROC,					glGetShaderiv)						\
	X(PFNGLGETSHADERINFOLOGPROC,			glGetShaderInfoLog)					\
	X(PFNGLCREATEPROGRAMPROC,				glCreateProgram)					\
	X(PFNGLDELETEPROGRAMPROC,				glDeleteProgram)					\
	X(PFNGLATTACHSHADERPROC,				glAttachShader)						\
	X(PFNGLLINKPROGRAMPROC,					glLinkProgram)						\
	X(PFNGLUSEPROGRAMPROC,					glUseProgram)						\
	X(PFNGLGETPROGRAMIVPROC,				glGetProgramiv)						\
	X(PFNGLGETPROGRAMINFOLOGPROC,			glGetProgramInfoLog)				\
	X(PFNGLGETUNIFORMLOCATIONPROC,			glGetUniformLocation)				\
	X(PFNGLUNIFORM1IPROC,					glUniform1i)						\
	X(PFNGLUNIFORM1FPROC,					glUniform1f)						\
	X(PFNGLUNIFORM2FPROC,					glUniform2f)						\
	X(PFNGLUNIFORM3FVPROC,					glUniform3fv)						\
	X(PFNGLUNIFORM4FVPROC,					glUniform4fv)						\
	X(PFNGLUNIFORMMATRIX3FVPROC,			glUniformMatrix3fv)					\
	X(PFNGLUNIFORMMATRIX4FVPROC,			glUniformMatrix4fv)

#ifdef __cplusplus
extern "C" {
#endif

#define BUGDOM_GL_DECLARE_PROC(type, name) extern type bgl_##name;
BUGDOM_GL_PROC_LIST(BUGDOM_GL_DECLARE_PROC)
#undef BUGDOM_GL_DECLARE_PROC

#ifdef __cplusplus
}
#endif

#define glActiveTexture				bgl_glActiveTexture
#define glGenBuffers				bgl_glGenBuffers
#define glDeleteBuffers				bgl_glDeleteBuffers
#define glBindBuffer				bgl_glBindBuffer
#define glBufferData				bgl_glBufferData
#define glBufferSubData				bgl_glBufferSubData
#define glGenVertexArrays			bgl_glGenVertexArrays
#define glDeleteVertexArrays		bgl_glDeleteVertexArrays
#define glBindVertexArray			bgl_glBindVertexArray
#define glEnableVertexAttribArray	bgl_glEnableVertexAttribArray
#define glDisableVertexAttribArray	bgl_glDisableVertexAttribArray
#define glVertexAttribPointer		bgl_glVertexAttribPointer
#define glVertexAttrib2f			bgl_glVertexAttrib2f
#define glVertexAttrib3f			bgl_glVertexAttrib3f
#define glVertexAttrib4f			bgl_glVertexAttrib4f
#define glCreateShader				bgl_glCreateShader
#define glDeleteShader				bgl_glDeleteShader
#define glShaderSource				bgl_glShaderSource
#define glCompileShader				bgl_glCompileShader
#define glGetShaderiv				bgl_glGetShaderiv
#define glGetShaderInfoLog			bgl_glGetShaderInfoLog
#define glCreateProgram				bgl_glCreateProgram
#define glDeleteProgram				bgl_glDeleteProgram
#define glAttachShader				bgl_glAttachShader
#define glLinkProgram				bgl_glLinkProgram
#define glUseProgram				bgl_glUseProgram
#define glGetProgramiv				bgl_glGetProgramiv
#define glGetProgramInfoLog			bgl_glGetProgramInfoLog
#define glGetUniformLocation		bgl_glGetUniformLocation
#define glUniform1i					bgl_glUniform1i
#define glUniform1f					bgl_glUniform1f
#define glUniform2f					bgl_glUniform2f
#define glUniform3fv				bgl_glUniform3fv
#define glUniform4fv				bgl_glUniform4fv
#define glUniformMatrix3fv			bgl_glUniformMatrix3fv
#define glUniformMatrix4fv			bgl_glUniformMatrix4fv

#endif // BUGDOM_USE_GL_LOADER

#ifdef __cplusplus
extern "C" {
#endif

// Resolves the post-1.1 entry points above. Must be called with a current context.
// Returns false if any symbol is missing. No-op on platforms that link GL directly.
bool GL_LoadFunctions(void);

#ifdef __cplusplus
}
#endif
