// RENDERER_MATH.H
// GL-free helpers for the shader renderer: fixed-function matrix emulation and
// CPU pixel-format conversion. Kept separate from Renderer.c so they can be unit
// tested without an OpenGL context (see Tests/RendererMathTests.c).
// This file is part of Bugdom. https://github.com/jorio/bugdom

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// All 4x4 matrices are 16 floats in OpenGL column-major order. This is also the
// raw memory layout of a QD3D TQ3Matrix4x4 (row-vector convention), so a QD3D
// matrix can be passed straight through.

void RenderMath_Identity(float m[16]);

// out = a * b, using OpenGL (column-vector) semantics. out may alias a or b.
void RenderMath_Multiply(const float a[16], const float b[16], float out[16]);

// Equivalent of glOrtho applied to an identity matrix.
void RenderMath_Ortho(float m[16], float left, float right, float bottom, float top, float zNear, float zFar);

// Inverse-transpose of the upper-left 3x3 of a modelview matrix, packed as a
// column-major mat3. Returns false (and writes the plain upper 3x3) if the matrix
// is singular.
bool RenderMath_NormalMatrix(const float modelView[16], float out[9]);

// Transforms a direction (w = 0) by a modelview matrix and normalizes the result.
// Matches what glLightfv(GL_POSITION) does to a directional light.
void RenderMath_TransformDirection(const float modelView[16], const float in[3], float out[3]);

// Legacy GL pixel layouts understood by RenderMath_ConvertToRGBA8.
enum
{
	kRenderPixelFormat_RGBA8_Bytes,		// GL_RGBA + GL_UNSIGNED_BYTE
	kRenderPixelFormat_RGB8_Bytes,		// GL_RGB  + GL_UNSIGNED_BYTE
	kRenderPixelFormat_BGR8_Bytes,		// GL_BGR  + GL_UNSIGNED_BYTE
	kRenderPixelFormat_BGRA8_Rev32,		// GL_BGRA + GL_UNSIGNED_INT_8_8_8_8_REV (native uint32 0xAARRGGBB)
	kRenderPixelFormat_BGRA5551_Rev16,	// GL_BGRA + GL_UNSIGNED_SHORT_1_5_5_5_REV (native uint16 ARRRRRGGGGGBBBBB)
	kRenderPixelFormat_Unsupported,
};

// Maps a (format, type) pair of GL enums to one of the layouts above.
int RenderMath_ClassifyPixelFormat(uint32_t glFormat, uint32_t glType);

// Bytes per source pixel for a layout returned by RenderMath_ClassifyPixelFormat.
int RenderMath_BytesPerPixel(int pixelFormat);

// Converts a width x height region to tightly packed RGBA8 bytes.
// srcRowLength is the source row pitch in *pixels* (GL_UNPACK_ROW_LENGTH
// semantics); pass 0 for tightly packed rows. If forceOpaque is set, alpha is
// forced to 255 (emulates a GL_RGB internal format).
void RenderMath_ConvertToRGBA8(
		int pixelFormat,
		const void* src,
		int width,
		int height,
		int srcRowLength,
		bool forceOpaque,
		uint8_t* dst);

#ifdef __cplusplus
}
#endif
