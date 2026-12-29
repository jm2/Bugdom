// RENDERERMATH.C
// GL-free helpers for the shader renderer. See renderer_math.h.
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include "renderer_math.h"
#include <math.h>
#include <string.h>

// Khronos enum values (kept local so this file doesn't need a GL header)
#define K_GL_RGB							0x1907
#define K_GL_RGBA							0x1908
#define K_GL_BGR							0x80E0
#define K_GL_BGRA							0x80E1
#define K_GL_UNSIGNED_BYTE					0x1401
#define K_GL_UNSIGNED_SHORT_1_5_5_5_REV		0x8366
#define K_GL_UNSIGNED_INT_8_8_8_8_REV		0x8367

void RenderMath_Identity(float m[16])
{
	memset(m, 0, 16 * sizeof(float));
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

void RenderMath_Multiply(const float a[16], const float b[16], float out[16])
{
	float r[16];
	for (int col = 0; col < 4; col++)
	{
		for (int row = 0; row < 4; row++)
		{
			r[col*4 + row] =
					a[0*4 + row] * b[col*4 + 0]
				+	a[1*4 + row] * b[col*4 + 1]
				+	a[2*4 + row] * b[col*4 + 2]
				+	a[3*4 + row] * b[col*4 + 3];
		}
	}
	memcpy(out, r, sizeof(r));
}

void RenderMath_Ortho(float m[16], float left, float right, float bottom, float top, float zNear, float zFar)
{
	RenderMath_Identity(m);
	m[0]  = 2.0f / (right - left);
	m[5]  = 2.0f / (top - bottom);
	m[10] = -2.0f / (zFar - zNear);
	m[12] = -(right + left) / (right - left);
	m[13] = -(top + bottom) / (top - bottom);
	m[14] = -(zFar + zNear) / (zFar - zNear);
}

bool RenderMath_NormalMatrix(const float mv[16], float out[9])
{
	// A[row][col] of the upper 3x3 in math notation (mv is column-major)
#define A(r,c) mv[(c)*4 + (r)]
	float c00 = A(1,1)*A(2,2) - A(1,2)*A(2,1);
	float c01 = A(1,2)*A(2,0) - A(1,0)*A(2,2);
	float c02 = A(1,0)*A(2,1) - A(1,1)*A(2,0);
	float det = A(0,0)*c00 + A(0,1)*c01 + A(0,2)*c02;

	if (fabsf(det) < 1e-20f)
	{
		for (int c = 0; c < 3; c++)
			for (int r = 0; r < 3; r++)
				out[c*3 + r] = A(r,c);
		return false;
	}

	float invDet = 1.0f / det;

	// Cofactor matrix C; inverse(A) = transpose(C) / det, so
	// transpose(inverse(A)) = C / det. Pack C/det column-major.
	float C[3][3];
	C[0][0] = c00;
	C[0][1] = c01;
	C[0][2] = c02;
	C[1][0] = A(0,2)*A(2,1) - A(0,1)*A(2,2);
	C[1][1] = A(0,0)*A(2,2) - A(0,2)*A(2,0);
	C[1][2] = A(0,1)*A(2,0) - A(0,0)*A(2,1);
	C[2][0] = A(0,1)*A(1,2) - A(0,2)*A(1,1);
	C[2][1] = A(0,2)*A(1,0) - A(0,0)*A(1,2);
	C[2][2] = A(0,0)*A(1,1) - A(0,1)*A(1,0);
#undef A

	for (int c = 0; c < 3; c++)
		for (int r = 0; r < 3; r++)
			out[c*3 + r] = C[r][c] * invDet;

	return true;
}

void RenderMath_TransformDirection(const float mv[16], const float in[3], float out[3])
{
	float x = mv[0]*in[0] + mv[4]*in[1] + mv[8]*in[2];
	float y = mv[1]*in[0] + mv[5]*in[1] + mv[9]*in[2];
	float z = mv[2]*in[0] + mv[6]*in[1] + mv[10]*in[2];
	float len = sqrtf(x*x + y*y + z*z);
	if (len > 1e-20f)
	{
		x /= len;
		y /= len;
		z /= len;
	}
	out[0] = x;
	out[1] = y;
	out[2] = z;
}

int RenderMath_ClassifyPixelFormat(uint32_t format, uint32_t type)
{
	if (format == K_GL_RGBA && type == K_GL_UNSIGNED_BYTE)				return kRenderPixelFormat_RGBA8_Bytes;
	if (format == K_GL_RGB && type == K_GL_UNSIGNED_BYTE)				return kRenderPixelFormat_RGB8_Bytes;
	if (format == K_GL_BGR && type == K_GL_UNSIGNED_BYTE)				return kRenderPixelFormat_BGR8_Bytes;
	if (format == K_GL_BGRA && type == K_GL_UNSIGNED_INT_8_8_8_8_REV)	return kRenderPixelFormat_BGRA8_Rev32;
	if (format == K_GL_BGRA && type == K_GL_UNSIGNED_SHORT_1_5_5_5_REV)	return kRenderPixelFormat_BGRA5551_Rev16;
	return kRenderPixelFormat_Unsupported;
}

int RenderMath_BytesPerPixel(int pixelFormat)
{
	switch (pixelFormat)
	{
		case kRenderPixelFormat_RGBA8_Bytes:		return 4;
		case kRenderPixelFormat_RGB8_Bytes:			return 3;
		case kRenderPixelFormat_BGR8_Bytes:			return 3;
		case kRenderPixelFormat_BGRA8_Rev32:		return 4;
		case kRenderPixelFormat_BGRA5551_Rev16:		return 2;
		default:									return 0;
	}
}

static inline uint8_t Expand5(unsigned v)
{
	return (uint8_t) ((v << 3) | (v >> 2));
}

void RenderMath_ConvertToRGBA8(
		int pixelFormat,
		const void* src,
		int width,
		int height,
		int srcRowLength,
		bool forceOpaque,
		uint8_t* dst)
{
	const int bpp = RenderMath_BytesPerPixel(pixelFormat);
	const size_t srcPitch = (size_t) (srcRowLength > 0 ? srcRowLength : width) * (size_t) bpp;
	const uint8_t* srcBytes = (const uint8_t*) src;

	for (int y = 0; y < height; y++)
	{
		const uint8_t* in = srcBytes + (size_t) y * srcPitch;
		uint8_t* out = dst + (size_t) y * (size_t) width * 4;

		switch (pixelFormat)
		{
			case kRenderPixelFormat_RGBA8_Bytes:
				memcpy(out, in, (size_t) width * 4);
				break;

			case kRenderPixelFormat_RGB8_Bytes:
				for (int x = 0; x < width; x++, in += 3, out += 4)
				{
					out[0] = in[0];
					out[1] = in[1];
					out[2] = in[2];
					out[3] = 0xFF;
				}
				break;

			case kRenderPixelFormat_BGR8_Bytes:
				for (int x = 0; x < width; x++, in += 3, out += 4)
				{
					out[0] = in[2];
					out[1] = in[1];
					out[2] = in[0];
					out[3] = 0xFF;
				}
				break;

			case kRenderPixelFormat_BGRA8_Rev32:
				for (int x = 0; x < width; x++, in += 4, out += 4)
				{
					uint32_t p;
					memcpy(&p, in, 4);					// native-endian 0xAARRGGBB
					out[0] = (uint8_t) (p >> 16);
					out[1] = (uint8_t) (p >> 8);
					out[2] = (uint8_t) (p);
					out[3] = (uint8_t) (p >> 24);
				}
				break;

			case kRenderPixelFormat_BGRA5551_Rev16:
				for (int x = 0; x < width; x++, in += 2, out += 4)
				{
					uint16_t p;
					memcpy(&p, in, 2);					// native-endian ARRRRRGGGGGBBBBB
					out[0] = Expand5((p >> 10) & 0x1F);
					out[1] = Expand5((p >> 5) & 0x1F);
					out[2] = Expand5(p & 0x1F);
					out[3] = (p & 0x8000) ? 0xFF : 0x00;
				}
				break;

			default:
				memset(out, 0xFF, (size_t) width * 4);
				break;
		}

		if (forceOpaque)
		{
			out = dst + (size_t) y * (size_t) width * 4;
			for (int x = 0; x < width; x++)
				out[x*4 + 3] = 0xFF;
		}
	}
}
