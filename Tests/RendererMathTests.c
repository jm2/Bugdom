//
// RendererMathTests.c
// Unit tests for the GL-free renderer helpers: matrix math that emulates the old
// fixed-function pipeline, and CPU conversion of legacy pixel formats to RGBA8.
//

#include "renderer_math.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)																\
	do {																		\
		if (!(cond)) {															\
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
			exit(1);															\
		}																		\
	} while (0)

#define CHECK_NEAR(a, b, eps) CHECK(fabsf((float)(a) - (float)(b)) <= (eps))

// GL enums (kept local so the test needs no GL headers)
#define T_GL_UNSIGNED_BYTE					0x1401
#define T_GL_RGB							0x1907
#define T_GL_RGBA							0x1908
#define T_GL_BGR							0x80E0
#define T_GL_BGRA							0x80E1
#define T_GL_UNSIGNED_INT_8_8_8_8_REV		0x8367
#define T_GL_UNSIGNED_SHORT_1_5_5_5_REV		0x8366

static void Transform(const float m[16], const float v[4], float out[4])
{
	for (int r = 0; r < 4; r++)
		out[r] = m[0*4+r]*v[0] + m[1*4+r]*v[1] + m[2*4+r]*v[2] + m[3*4+r]*v[3];
}

static void TestIdentityAndMultiply(void)
{
	float id[16], m[16], out[16];
	RenderMath_Identity(id);
	for (int i = 0; i < 16; i++)
		CHECK(id[i] == ((i % 5 == 0) ? 1.0f : 0.0f));

	for (int i = 0; i < 16; i++)
		m[i] = (float) (i * 3 % 7) - 2.5f;

	RenderMath_Multiply(id, m, out);
	CHECK(memcmp(out, m, sizeof(out)) == 0);
	RenderMath_Multiply(m, id, out);
	CHECK(memcmp(out, m, sizeof(out)) == 0);

	// A translation followed by a scale, applied to a point (column-vector semantics)
	float t[16], s[16], ts[16];
	RenderMath_Identity(t);
	t[12] = 10; t[13] = 20; t[14] = 30;
	RenderMath_Identity(s);
	s[0] = 2; s[5] = 3; s[10] = 4;
	RenderMath_Multiply(t, s, ts);			// ts * p = t * (s * p)
	float p[4] = { 1, 1, 1, 1 }, q[4];
	Transform(ts, p, q);
	CHECK_NEAR(q[0], 12, 1e-5f);
	CHECK_NEAR(q[1], 23, 1e-5f);
	CHECK_NEAR(q[2], 34, 1e-5f);
	CHECK_NEAR(q[3], 1, 1e-5f);

	// Aliasing: out may be the same as an input
	float a[16];
	memcpy(a, t, sizeof(a));
	RenderMath_Multiply(a, s, a);
	CHECK(memcmp(a, ts, sizeof(a)) == 0);
	memcpy(a, s, sizeof(a));
	RenderMath_Multiply(t, a, a);
	CHECK(memcmp(a, ts, sizeof(a)) == 0);
}

static void TestOrtho(void)
{
	float m[16];
	RenderMath_Ortho(m, -320, 320, 240, -240, 0, 1000);

	float corner[4] = { -320, 240, 0, 1 }, out[4];
	Transform(m, corner, out);
	CHECK_NEAR(out[0], -1, 1e-5f);
	CHECK_NEAR(out[1], -1, 1e-5f);
	CHECK_NEAR(out[2], -1, 1e-5f);

	float other[4] = { 320, -240, -1000, 1 };
	Transform(m, other, out);
	CHECK_NEAR(out[0], 1, 1e-5f);
	CHECK_NEAR(out[1], 1, 1e-5f);
	CHECK_NEAR(out[2], 1, 1e-5f);
}

static void TestNormalMatrixAndDirections(void)
{
	// Non-uniform scale: normals must use the inverse-transpose
	float mv[16], n[9];
	RenderMath_Identity(mv);
	mv[0] = 2; mv[5] = 1; mv[10] = 0.5f;
	CHECK(RenderMath_NormalMatrix(mv, n));
	CHECK_NEAR(n[0], 0.5f, 1e-5f);
	CHECK_NEAR(n[4], 1.0f, 1e-5f);
	CHECK_NEAR(n[8], 2.0f, 1e-5f);

	// Rotation about Z by 90 degrees: normal matrix equals the rotation
	float rz[16];
	RenderMath_Identity(rz);
	rz[0] = 0; rz[1] = 1; rz[4] = -1; rz[5] = 0;
	CHECK(RenderMath_NormalMatrix(rz, n));
	CHECK_NEAR(n[0], 0, 1e-5f);
	CHECK_NEAR(n[1], 1, 1e-5f);
	CHECK_NEAR(n[3], -1, 1e-5f);

	float dir[3] = { 3, 0, 0 }, outDir[3];
	RenderMath_TransformDirection(rz, dir, outDir);
	CHECK_NEAR(outDir[0], 0, 1e-5f);
	CHECK_NEAR(outDir[1], 1, 1e-5f);
	CHECK_NEAR(outDir[2], 0, 1e-5f);

	// Translation doesn't affect directions
	float tr[16];
	RenderMath_Identity(tr);
	tr[12] = 100; tr[13] = -50;
	float d2[3] = { 0, 0, -2 };
	RenderMath_TransformDirection(tr, d2, outDir);
	CHECK_NEAR(outDir[2], -1, 1e-5f);

	// Singular matrices are reported
	float zero[16] = { 0 };
	zero[15] = 1;
	CHECK(!RenderMath_NormalMatrix(zero, n));
}

static void TestPixelFormatClassification(void)
{
	CHECK(RenderMath_ClassifyPixelFormat(T_GL_RGBA, T_GL_UNSIGNED_BYTE) == kRenderPixelFormat_RGBA8_Bytes);
	CHECK(RenderMath_ClassifyPixelFormat(T_GL_RGB, T_GL_UNSIGNED_BYTE) == kRenderPixelFormat_RGB8_Bytes);
	CHECK(RenderMath_ClassifyPixelFormat(T_GL_BGR, T_GL_UNSIGNED_BYTE) == kRenderPixelFormat_BGR8_Bytes);
	CHECK(RenderMath_ClassifyPixelFormat(T_GL_BGRA, T_GL_UNSIGNED_INT_8_8_8_8_REV) == kRenderPixelFormat_BGRA8_Rev32);
	CHECK(RenderMath_ClassifyPixelFormat(T_GL_BGRA, T_GL_UNSIGNED_SHORT_1_5_5_5_REV) == kRenderPixelFormat_BGRA5551_Rev16);
	CHECK(RenderMath_ClassifyPixelFormat(T_GL_RGBA, T_GL_UNSIGNED_SHORT_1_5_5_5_REV) == kRenderPixelFormat_Unsupported);

	CHECK(RenderMath_BytesPerPixel(kRenderPixelFormat_RGBA8_Bytes) == 4);
	CHECK(RenderMath_BytesPerPixel(kRenderPixelFormat_RGB8_Bytes) == 3);
	CHECK(RenderMath_BytesPerPixel(kRenderPixelFormat_BGR8_Bytes) == 3);
	CHECK(RenderMath_BytesPerPixel(kRenderPixelFormat_BGRA8_Rev32) == 4);
	CHECK(RenderMath_BytesPerPixel(kRenderPixelFormat_BGRA5551_Rev16) == 2);
}

static void TestPixelConversion(void)
{
	uint8_t out[4 * 4];

	// RGB bytes -> opaque RGBA
	const uint8_t rgb[] = { 1, 2, 3,  4, 5, 6 };
	RenderMath_ConvertToRGBA8(kRenderPixelFormat_RGB8_Bytes, rgb, 2, 1, 0, false, out);
	const uint8_t rgbWant[] = { 1, 2, 3, 255,  4, 5, 6, 255 };
	CHECK(memcmp(out, rgbWant, sizeof(rgbWant)) == 0);

	// BGR bytes -> swizzled
	const uint8_t bgr[] = { 3, 2, 1 };
	RenderMath_ConvertToRGBA8(kRenderPixelFormat_BGR8_Bytes, bgr, 1, 1, 0, false, out);
	CHECK(out[0] == 1 && out[1] == 2 && out[2] == 3 && out[3] == 255);

	// BGRA 8_8_8_8_REV: native uint32 0xAARRGGBB
	const uint32_t argb[] = { 0x80112233u };
	RenderMath_ConvertToRGBA8(kRenderPixelFormat_BGRA8_Rev32, argb, 1, 1, 0, false, out);
	CHECK(out[0] == 0x11 && out[1] == 0x22 && out[2] == 0x33 && out[3] == 0x80);

	// forceOpaque emulates a GL_RGB internal format
	RenderMath_ConvertToRGBA8(kRenderPixelFormat_BGRA8_Rev32, argb, 1, 1, 0, true, out);
	CHECK(out[3] == 255);

	// 1_5_5_5_REV: ARRRRRGGGGGBBBBB, 5-bit channels expand to full range
	const uint16_t px16[] = {
		(uint16_t) (0x8000 | (31 << 10) | (0 << 5) | 0),		// opaque red
		(uint16_t) ((0 << 10) | (31 << 5) | 16),				// transparent green-ish
	};
	RenderMath_ConvertToRGBA8(kRenderPixelFormat_BGRA5551_Rev16, px16, 2, 1, 0, false, out);
	CHECK(out[0] == 255 && out[1] == 0 && out[2] == 0 && out[3] == 255);
	CHECK(out[4] == 0 && out[5] == 255 && out[6] >= 128 && out[6] <= 136 && out[7] == 0);

	// Source row length (GL_UNPACK_ROW_LENGTH) skips padding pixels
	const uint8_t rgba[] = {
		10, 11, 12, 13,   99, 99, 99, 99,   99, 99, 99, 99,
		20, 21, 22, 23,   99, 99, 99, 99,   99, 99, 99, 99,
	};
	RenderMath_ConvertToRGBA8(kRenderPixelFormat_RGBA8_Bytes, rgba, 1, 2, 3, false, out);
	const uint8_t rgbaWant[] = { 10, 11, 12, 13,  20, 21, 22, 23 };
	CHECK(memcmp(out, rgbaWant, sizeof(rgbaWant)) == 0);
}

int main(void)
{
	TestIdentityAndMultiply();
	TestOrtho();
	TestNormalMatrixAndDirections();
	TestPixelFormatClassification();
	TestPixelConversion();
	printf("RendererMathTests: all passed\n");
	return 0;
}
