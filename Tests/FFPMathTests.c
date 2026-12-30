//
// FFPMathTests.c
// Unit tests for the CPU half of the fixed-function emulation layer
// (OGL_FFPMath.c): matrix helpers that must match classic OpenGL exactly,
// the normal matrix used for lighting, and texture upload conversion.
//

#define N2_FFP_IMPLEMENTATION 1		// the real GL entry points, not the emulation macros
#include "ogl_gl.h"
#include "ogl_ffp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)																\
	do {																		\
		if (!(cond)) {															\
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);		\
			exit(1);															\
		}																		\
	} while (0)

static bool Near(float a, float b)
{
	return fabsf(a - b) <= 1e-5f * (1.0f + fabsf(a) + fabsf(b));
}

static bool MatNear(const float* a, const float* b, int n)
{
	for (int i = 0; i < n; i++)
	{
		if (!Near(a[i], b[i]))
			return false;
	}
	return true;
}

// Column-major 4x4 times (x, y, z, w)
static void Transform(const float m[16], const float in[4], float out[4])
{
	for (int row = 0; row < 4; row++)
		out[row] = m[0*4 + row] * in[0] + m[1*4 + row] * in[1] + m[2*4 + row] * in[2] + m[3*4 + row] * in[3];
}

// Column-major 3x3 times (x, y, z)
static void Transform3(const float m[9], const float in[3], float out[3])
{
	for (int row = 0; row < 3; row++)
		out[row] = m[0*3 + row] * in[0] + m[1*3 + row] * in[1] + m[2*3 + row] * in[2];
}

static void TestIdentityAndMultiply(void)
{
	float id[16], m[16], out[16];
	FFP_Mat4_Identity(id);
	for (int i = 0; i < 16; i++)
		CHECK(id[i] == ((i % 5) == 0 ? 1.0f : 0.0f));

	for (int i = 0; i < 16; i++)
		m[i] = (float) (i * 3 - 7) * 0.25f;

	FFP_Mat4_Multiply(id, m, out);
	CHECK(MatNear(out, m, 16));
	FFP_Mat4_Multiply(m, id, out);
	CHECK(MatNear(out, m, 16));

	// out = a * b applies b first, then a (glMultMatrix order)
	float t[16], s[16], ts[16];
	FFP_Mat4_Identity(t);
	t[12] = 10.0f;			// translate x by 10
	FFP_Mat4_Identity(s);
	s[0] = 2.0f;			// scale x by 2
	FFP_Mat4_Multiply(t, s, ts);
	float p[4] = {1, 0, 0, 1}, q[4];
	Transform(ts, p, q);
	CHECK(Near(q[0], 12.0f));		// scaled to 2, then moved to 12

	// Multiply tolerates aliasing its output with an input
	float alias[16];
	memcpy(alias, t, sizeof(alias));
	FFP_Mat4_Multiply(alias, s, alias);
	CHECK(MatNear(alias, ts, 16));
}

static void TestOrthoAndFrustum(void)
{
	float m[16];

	// glOrtho(0, 640, 480, 0, -1, 1): the game's 2D pane
	FFP_Mat4_Ortho(m, 0, 640, 480, 0, -1, 1);
	float tl[4] = {0, 0, 0, 1}, br[4] = {640, 480, 0, 1}, c[4], d[4];
	Transform(m, tl, c);
	Transform(m, br, d);
	CHECK(Near(c[0], -1) && Near(c[1], 1));		// top-left corner of NDC
	CHECK(Near(d[0], 1) && Near(d[1], -1));
	CHECK(Near(c[3], 1));

	// Degenerate input gives identity instead of dividing by zero
	FFP_Mat4_Ortho(m, 5, 5, 0, 1, 0, 1);
	float id[16];
	FFP_Mat4_Identity(id);
	CHECK(MatNear(m, id, 16));

	// glFrustum: near plane corners map to NDC corners, near/far to -1/+1
	FFP_Mat4_Frustum(m, -2, 2, -1, 1, 1, 100);
	float nearCorner[4] = {2, 1, -1, 1}, farPoint[4] = {0, 0, -100, 1};
	Transform(m, nearCorner, c);
	CHECK(Near(c[0] / c[3], 1) && Near(c[1] / c[3], 1) && Near(c[2] / c[3], -1));
	Transform(m, farPoint, c);
	CHECK(Near(c[2] / c[3], 1));

	FFP_Mat4_Frustum(m, -1, 1, -1, 1, 1, 1);
	CHECK(MatNear(m, id, 16));
}

static void TestRotate(void)
{
	float m[16];
	float x[4] = {1, 0, 0, 0}, out[4];

	// glRotatef(90, 0, 0, 1): +x turns into +y (counter-clockwise)
	FFP_Mat4_Rotate(m, 90, 0, 0, 1);
	Transform(m, x, out);
	CHECK(Near(out[0], 0) && Near(out[1], 1) && Near(out[2], 0));

	// The axis needn't be normalized
	FFP_Mat4_Rotate(m, 90, 0, 0, 5);
	Transform(m, x, out);
	CHECK(Near(out[1], 1));

	// Rotations are orthonormal
	FFP_Mat4_Rotate(m, 33, 1, 2, 3);
	for (int a = 0; a < 3; a++)
	{
		for (int b = 0; b < 3; b++)
		{
			float dot = m[a*4+0] * m[b*4+0] + m[a*4+1] * m[b*4+1] + m[a*4+2] * m[b*4+2];
			CHECK(Near(dot, a == b ? 1.0f : 0.0f));
		}
	}

	// A zero axis is identity
	FFP_Mat4_Rotate(m, 45, 0, 0, 0);
	float id[16];
	FFP_Mat4_Identity(id);
	CHECK(MatNear(m, id, 16));
}

static void TestNormalMatrix(void)
{
	float mv[16], n[9];

	// Pure rotation: the normal matrix is the rotation itself
	FFP_Mat4_Rotate(mv, 40, 0.3f, 1, -0.2f);
	mv[12] = 5; mv[13] = -3; mv[14] = 2;		// translation never affects normals
	FFP_Mat4_NormalMatrix(mv, n);
	for (int col = 0; col < 3; col++)
		for (int row = 0; row < 3; row++)
			CHECK(Near(n[col*3 + row], mv[col*4 + row]));

	// Non-uniform scale and shear: normals must stay perpendicular to transformed
	// surfaces. Transform two tangents and the normal of a plane and check the
	// transformed normal is still perpendicular to both. (A transposed result,
	// the bug this guards against, fails this.)
	float rot[16], scale[16], shear[16], tmp[16];
	FFP_Mat4_Rotate(rot, 30, 1, 1, 0);
	FFP_Mat4_Identity(scale);
	scale[0] = 3.0f; scale[5] = 0.5f; scale[10] = 1.5f;
	FFP_Mat4_Identity(shear);
	shear[4] = 0.7f;			// x += 0.7 y
	FFP_Mat4_Multiply(rot, scale, tmp);
	FFP_Mat4_Multiply(tmp, shear, mv);
	FFP_Mat4_NormalMatrix(mv, n);

	const float t1[4] = {1, 2, 0, 0}, t2[4] = {0, 1, -1, 0};
	const float normal[3] = {-2, 1, 1};		// t1 x t2
	float mt1[4], mt2[4], mn[3];
	Transform(mv, t1, mt1);
	Transform(mv, t2, mt2);
	Transform3(n, normal, mn);
	CHECK(fabsf(mn[0]*mt1[0] + mn[1]*mt1[1] + mn[2]*mt1[2]) < 1e-4f);
	CHECK(fabsf(mn[0]*mt2[0] + mn[1]*mt2[1] + mn[2]*mt2[2]) < 1e-4f);

	// N * M3 transposed is the identity (N = inverse-transpose of M3)
	for (int r = 0; r < 3; r++)
	{
		for (int c = 0; c < 3; c++)
		{
			float sum = 0;
			for (int k = 0; k < 3; k++)
				sum += n[k*3 + r] * mv[k*4 + c];		// (N)[r][k] * (M^T)[k][c] = N[r][k] * M[c][k]
			CHECK(Near(sum, r == c ? 1.0f : 0.0f));
		}
	}

	// Singular input falls back to the 3x3 itself instead of NaNs
	float flat[16];
	FFP_Mat4_Identity(flat);
	flat[10] = 0.0f;
	FFP_Mat4_NormalMatrix(flat, n);
	for (int i = 0; i < 9; i++)
		CHECK(isfinite(n[i]));
}

static void TestPixelConversion(void)
{
	uint8_t out[4 * 4];

	// RGBA8 passes through; forceOpaque drops alpha
	const uint8_t rgba[8] = {1, 2, 3, 4, 5, 6, 7, 8};
	CHECK(FFP_ConvertPixelsToRGBA8(rgba, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, false, 4, out));
	CHECK(memcmp(out, rgba, 8) == 0);
	CHECK(FFP_ConvertPixelsToRGBA8(rgba, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, true, 4, out));
	CHECK(out[3] == 255 && out[7] == 255 && out[4] == 5);

	// BGRA swaps red and blue
	const uint8_t bgra[4] = {10, 20, 30, 40};
	CHECK(FFP_ConvertPixelsToRGBA8(bgra, 1, 1, GL_BGRA, GL_UNSIGNED_BYTE, false, 4, out));
	CHECK(out[0] == 30 && out[1] == 20 && out[2] == 10 && out[3] == 40);

	// RGB rows honor GL_UNPACK_ALIGNMENT (3-byte pixels, 1 pixel wide: rows padded to 4)
	const uint8_t rgbPadded[8] = {1, 2, 3, 0xEE, 4, 5, 6, 0xEE};
	CHECK(FFP_ConvertPixelsToRGBA8(rgbPadded, 1, 2, GL_RGB, GL_UNSIGNED_BYTE, false, 4, out));
	CHECK(out[0] == 1 && out[3] == 255 && out[4] == 4 && out[6] == 6 && out[7] == 255);
	const uint8_t rgbTight[6] = {1, 2, 3, 4, 5, 6};
	CHECK(FFP_ConvertPixelsToRGBA8(rgbTight, 1, 2, GL_RGB, GL_UNSIGNED_BYTE, false, 1, out));
	CHECK(out[4] == 4 && out[5] == 5 && out[6] == 6);

	// Luminance and alpha formats expand the way fixed-function GL sampled them
	const uint8_t lum[1] = {77}, la[2] = {90, 12}, alpha[1] = {33};
	CHECK(FFP_ConvertPixelsToRGBA8(lum, 1, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, false, 1, out));
	CHECK(out[0] == 77 && out[1] == 77 && out[2] == 77 && out[3] == 255);
	CHECK(FFP_ConvertPixelsToRGBA8(la, 1, 1, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, false, 1, out));
	CHECK(out[0] == 90 && out[3] == 12);
	CHECK(FFP_ConvertPixelsToRGBA8(alpha, 1, 1, GL_ALPHA, GL_UNSIGNED_BYTE, false, 1, out));
	CHECK(out[0] == 255 && out[3] == 33);

	// Packed 32-bit: _REV has component 0 in the low byte (the game's Mac-era BGRA uploads)
	uint32_t rev = 0x44332211u;		// a=0x44 r=0x33 g=0x22 b=0x11 as BGRA
	CHECK(FFP_ConvertPixelsToRGBA8(&rev, 1, 1, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, false, 4, out));
	CHECK(out[0] == 0x33 && out[1] == 0x22 && out[2] == 0x11 && out[3] == 0x44);
	uint32_t fwd = 0x11223344u;		// b=0x11 g=0x22 r=0x33 a=0x44 as BGRA, component 0 high
	CHECK(FFP_ConvertPixelsToRGBA8(&fwd, 1, 1, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8, false, 4, out));
	CHECK(out[0] == 0x33 && out[1] == 0x22 && out[2] == 0x11 && out[3] == 0x44);

	// 1-5-5-5: full-scale channels expand to 255, the 1-bit alpha to 0 or 255
	uint16_t arrrrrgggggbbbbb = (uint16_t) ((1u << 15) | (31u << 10) | (0u << 5) | 16u);
	CHECK(FFP_ConvertPixelsToRGBA8(&arrrrrgggggbbbbb, 1, 1, GL_BGRA, GL_UNSIGNED_SHORT_1_5_5_5_REV, false, 2, out));
	CHECK(out[0] == 255 && out[1] == 0 && out[2] == 132 && out[3] == 255);
	uint16_t clear = 0x7FFF;
	CHECK(FFP_ConvertPixelsToRGBA8(&clear, 1, 1, GL_BGRA, GL_UNSIGNED_SHORT_1_5_5_5_REV, false, 2, out));
	CHECK(out[3] == 0);

	// 4-4-4-4
	uint16_t argb4 = 0xF80Fu;		// a=F r=8 g=0 b=F as BGRA
	CHECK(FFP_ConvertPixelsToRGBA8(&argb4, 1, 1, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4_REV, false, 2, out));
	CHECK(out[0] == 0x88 && out[1] == 0x00 && out[2] == 0xFF && out[3] == 0xFF);

	// Unsupported combinations and bad arguments are refused, never misread
	CHECK(!FFP_ConvertPixelsToRGBA8(rgba, 1, 1, GL_RGB, GL_UNSIGNED_SHORT_1_5_5_5_REV, false, 4, out));
	CHECK(!FFP_ConvertPixelsToRGBA8(rgba, 1, 1, GL_RGBA, GL_FLOAT, false, 4, out));
	CHECK(!FFP_ConvertPixelsToRGBA8(NULL, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, false, 4, out));
	CHECK(!FFP_ConvertPixelsToRGBA8(rgba, 0, 1, GL_RGBA, GL_UNSIGNED_BYTE, false, 4, out));
	CHECK(!FFP_ConvertPixelsToRGBA8(rgba, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, false, 4, NULL));

	// A bogus alignment is treated as the GL default (4)
	CHECK(FFP_ConvertPixelsToRGBA8(rgbPadded, 1, 2, GL_RGB, GL_UNSIGNED_BYTE, false, 3, out));
	CHECK(out[4] == 4);
}

int main(void)
{
	TestIdentityAndMultiply();
	TestOrthoAndFrustum();
	TestRotate();
	TestNormalMatrix();
	TestPixelConversion();
	printf("FFPMathTests: all passed\n");
	return 0;
}
