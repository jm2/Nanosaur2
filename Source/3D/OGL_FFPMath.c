//
// OGL_FFPMath.c
// CPU-only helpers for the fixed-function emulation layer (matrix math and
// texture format conversion). Kept free of GL calls so unit tests can link it
// without a GL context.
//

#define N2_FFP_IMPLEMENTATION 1
#include "ogl_gl.h"

#include <math.h>
#include <string.h>

/****************************/
/*    MATRIX MATH           */
/****************************/

void FFP_Mat4_Identity(float m[16])
{
	memset(m, 0, sizeof(float) * 16);
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

void FFP_Mat4_Multiply(const float a[16], const float b[16], float out[16])
{
	float r[16];
	for (int col = 0; col < 4; col++)
	{
		for (int row = 0; row < 4; row++)
		{
			r[col*4 + row] =
				a[0*4 + row] * b[col*4 + 0] +
				a[1*4 + row] * b[col*4 + 1] +
				a[2*4 + row] * b[col*4 + 2] +
				a[3*4 + row] * b[col*4 + 3];
		}
	}
	memcpy(out, r, sizeof(r));
}

void FFP_Mat4_Ortho(float m[16], float l, float r, float b, float t, float n, float f)
{
	FFP_Mat4_Identity(m);
	if (r == l || t == b || f == n)
		return;
	m[0]  = 2.0f / (r - l);
	m[5]  = 2.0f / (t - b);
	m[10] = -2.0f / (f - n);
	m[12] = -(r + l) / (r - l);
	m[13] = -(t + b) / (t - b);
	m[14] = -(f + n) / (f - n);
}

void FFP_Mat4_Frustum(float m[16], float l, float r, float b, float t, float n, float f)
{
	memset(m, 0, sizeof(float) * 16);
	if (r == l || t == b || f == n)
	{
		FFP_Mat4_Identity(m);
		return;
	}
	m[0]  = 2.0f * n / (r - l);
	m[5]  = 2.0f * n / (t - b);
	m[8]  = (r + l) / (r - l);
	m[9]  = (t + b) / (t - b);
	m[10] = -(f + n) / (f - n);
	m[11] = -1.0f;
	m[14] = -2.0f * f * n / (f - n);
}

void FFP_Mat4_Rotate(float m[16], float angleDegrees, float x, float y, float z)
{
	float len = sqrtf(x*x + y*y + z*z);
	FFP_Mat4_Identity(m);
	if (len <= 0.0f)
		return;
	x /= len; y /= len; z /= len;

	float rad = angleDegrees * (3.14159265358979323846f / 180.0f);
	float c = cosf(rad);
	float s = sinf(rad);
	float ic = 1.0f - c;

	m[0] = x*x*ic + c;		m[4] = x*y*ic - z*s;	m[8]  = x*z*ic + y*s;
	m[1] = y*x*ic + z*s;	m[5] = y*y*ic + c;		m[9]  = y*z*ic - x*s;
	m[2] = x*z*ic - y*s;	m[6] = y*z*ic + x*s;	m[10] = z*z*ic + c;
}

void FFP_Mat4_NormalMatrix(const float mv[16], float out[9])
{
	// inverse-transpose of the upper-left 3x3, column-major
	float a = mv[0], b = mv[4], c = mv[8];
	float d = mv[1], e = mv[5], f = mv[9];
	float g = mv[2], h = mv[6], i = mv[10];

	float A =  (e*i - f*h);
	float B = -(d*i - f*g);
	float C =  (d*h - e*g);
	float det = a*A + b*B + c*C;

	if (fabsf(det) < 1e-20f)
	{
		out[0] = a; out[1] = d; out[2] = g;
		out[3] = b; out[4] = e; out[5] = h;
		out[6] = c; out[7] = f; out[8] = i;
		return;
	}

	float invDet = 1.0f / det;

	// inverse-transpose == cofactor matrix / det. A, B, C are the cofactors of
	// row 0 (columns 0, 1, 2); store column-major for glUniformMatrix3fv.
	out[0] = A * invDet;						// row 0, col 0
	out[1] = -(b*i - c*h) * invDet;				// row 1, col 0
	out[2] =  (b*f - c*e) * invDet;				// row 2, col 0
	out[3] = B * invDet;						// row 0, col 1
	out[4] =  (a*i - c*g) * invDet;				// row 1, col 1
	out[5] = -(a*f - c*d) * invDet;				// row 2, col 1
	out[6] = C * invDet;						// row 0, col 2
	out[7] = -(a*h - b*g) * invDet;				// row 1, col 2
	out[8] =  (a*e - b*d) * invDet;				// row 2, col 2
}


/****************************/
/*    TEXTURE CONVERSION    */
/****************************/

static inline uint8_t Expand5(uint32_t v)
{
	return (uint8_t)((v << 3) | (v >> 2));
}

static inline uint8_t Expand4(uint32_t v)
{
	return (uint8_t)((v << 4) | v);
}

bool FFP_ConvertPixelsToRGBA8(const void* src, int width, int height,
							  GLenum format, GLenum type, bool forceOpaque,
							  int unpackAlignment, uint8_t* dst)
{
	if (!src || !dst || width <= 0 || height <= 0)
		return false;

	if (unpackAlignment != 1 && unpackAlignment != 2 && unpackAlignment != 4 && unpackAlignment != 8)
		unpackAlignment = 4;

	int components;
	size_t bytesPerPixel;

	switch (type)
	{
		case GL_UNSIGNED_BYTE:
			switch (format)
			{
				case GL_RGBA:
				case GL_BGRA:				components = 4; break;
				case GL_RGB:
				case GL_BGR:				components = 3; break;
				case GL_LUMINANCE_ALPHA:	components = 2; break;
				case GL_LUMINANCE:
				case GL_ALPHA:				components = 1; break;
				default:					return false;
			}
			bytesPerPixel = (size_t) components;
			break;

		case GL_UNSIGNED_INT_8_8_8_8_REV:
		case GL_UNSIGNED_INT_8_8_8_8:
			if (format != GL_RGBA && format != GL_BGRA)
				return false;
			bytesPerPixel = 4;
			break;

		case GL_UNSIGNED_SHORT_1_5_5_5_REV:
		case GL_UNSIGNED_SHORT_4_4_4_4_REV:
			if (format != GL_RGBA && format != GL_BGRA)
				return false;
			bytesPerPixel = 2;
			break;

		default:
			return false;
	}

	size_t rowBytes = (size_t) width * bytesPerPixel;
	size_t rowStride = (rowBytes + (size_t) unpackAlignment - 1) & ~((size_t) unpackAlignment - 1);

	for (int y = 0; y < height; y++)
	{
		const uint8_t* row = (const uint8_t*) src + (size_t) y * rowStride;
		uint8_t* out = dst + (size_t) y * (size_t) width * 4;

		for (int x = 0; x < width; x++, out += 4)
		{
			uint8_t r = 0, g = 0, b = 0, a = 255;

			switch (type)
			{
				case GL_UNSIGNED_BYTE:
				{
					const uint8_t* p = row + (size_t) x * bytesPerPixel;
					switch (format)
					{
						case GL_RGBA:				r = p[0]; g = p[1]; b = p[2]; a = p[3]; break;
						case GL_BGRA:				b = p[0]; g = p[1]; r = p[2]; a = p[3]; break;
						case GL_RGB:				r = p[0]; g = p[1]; b = p[2]; break;
						case GL_BGR:				b = p[0]; g = p[1]; r = p[2]; break;
						case GL_LUMINANCE_ALPHA:	r = g = b = p[0]; a = p[1]; break;
						case GL_LUMINANCE:			r = g = b = p[0]; break;
						case GL_ALPHA:				r = g = b = 255; a = p[0]; break;
					}
					break;
				}

				case GL_UNSIGNED_INT_8_8_8_8_REV:
				{
					uint32_t v;
					memcpy(&v, row + (size_t) x * 4, 4);
					// component 0 in the low byte
					uint8_t c0 = (uint8_t)(v), c1 = (uint8_t)(v >> 8), c2 = (uint8_t)(v >> 16), c3 = (uint8_t)(v >> 24);
					if (format == GL_BGRA)	{ b = c0; g = c1; r = c2; a = c3; }
					else					{ r = c0; g = c1; b = c2; a = c3; }
					break;
				}

				case GL_UNSIGNED_INT_8_8_8_8:
				{
					uint32_t v;
					memcpy(&v, row + (size_t) x * 4, 4);
					// component 0 in the high byte
					uint8_t c0 = (uint8_t)(v >> 24), c1 = (uint8_t)(v >> 16), c2 = (uint8_t)(v >> 8), c3 = (uint8_t)(v);
					if (format == GL_BGRA)	{ b = c0; g = c1; r = c2; a = c3; }
					else					{ r = c0; g = c1; b = c2; a = c3; }
					break;
				}

				case GL_UNSIGNED_SHORT_1_5_5_5_REV:
				{
					uint16_t v;
					memcpy(&v, row + (size_t) x * 2, 2);
					uint32_t c0 = v & 31, c1 = (v >> 5) & 31, c2 = (v >> 10) & 31, c3 = (v >> 15) & 1;
					if (format == GL_BGRA)	{ b = Expand5(c0); g = Expand5(c1); r = Expand5(c2); }
					else					{ r = Expand5(c0); g = Expand5(c1); b = Expand5(c2); }
					a = c3 ? 255 : 0;
					break;
				}

				case GL_UNSIGNED_SHORT_4_4_4_4_REV:
				{
					uint16_t v;
					memcpy(&v, row + (size_t) x * 2, 2);
					uint32_t c0 = v & 15, c1 = (v >> 4) & 15, c2 = (v >> 8) & 15, c3 = (v >> 12) & 15;
					if (format == GL_BGRA)	{ b = Expand4(c0); g = Expand4(c1); r = Expand4(c2); }
					else					{ r = Expand4(c0); g = Expand4(c1); b = Expand4(c2); }
					a = Expand4(c3);
					break;
				}
			}

			out[0] = r;
			out[1] = g;
			out[2] = b;
			out[3] = forceOpaque ? 255 : a;
		}
	}

	return true;
}
