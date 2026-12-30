//
// ogl_ffp.h
// OpenGL 1.x fixed-function pipeline emulation for OpenGL ES 3.0 and
// OpenGL 3.3+ Core.
//
// Nanosaur 2 was written against the fixed-function pipeline: immediate mode
// (glBegin/glEnd), client-side vertex arrays, matrix stacks, per-vertex
// lighting, fog, alpha test, texture environment combiners and sphere-map
// texture coordinate generation. None of that exists in OpenGL ES 3.0 or in a
// Core profile context.
//
// This module reimplements the subset the game uses on top of generated GLSL
// programs and streamed vertex buffers. The legacy entry points are remapped
// to FFP_* functions by macros below, so game code keeps calling glBegin(),
// glEnable(GL_LIGHTING), glTexEnvi(), ... unchanged.
//
// Translation units that implement the emulation (or need the real driver
// entry points) define N2_FFP_IMPLEMENTATION before including ogl_gl.h.
//

#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#if N2_GLES3
typedef double GLdouble;
#endif

#define FFP_MAX_TEXTURE_UNITS	2
#define FFP_MAX_LIGHTS			8
#define FFP_MAX_SHADER_LIGHTS	4

/********** LIFECYCLE **********/

// Call once a context is current and OGL_LoadFunctions() succeeded.
bool FFP_Init(void);

// Releases every GL object the emulation owns (context must be current).
void FFP_Shutdown(void);

// Call at the start of each frame: recycles the streaming vertex buffers.
void FFP_BeginFrame(void);

// Human-readable description of the context/shader language in use.
const char* FFP_GetBackendName(void);

/********** STATIC GEOMETRY CACHE **********/
//
// Client-side vertex arrays are normally streamed to the GPU on every draw.
// Geometry that doesn't change between frames (BG3D models) can instead be
// cached in GPU buffers: call FFP_SetStaticArrayKey() right before the
// glDrawElements() call with a stable owner pointer and a version number
// that the owner bumps whenever it rewrites its arrays.
//

void FFP_SetStaticArrayKey(const void* owner, uint32_t version);
void FFP_ReleaseStaticArrays(const void* owner);
void FFP_ReleaseAllStaticArrays(void);

/********** STATISTICS **********/

typedef struct
{
	uint32_t	drawCalls;
	uint32_t	programSwitches;
	uint32_t	programsCompiled;
	uint32_t	streamedBytes;
	uint32_t	cachedDraws;
} FFPFrameStats;

void FFP_GetFrameStats(FFPFrameStats* outStats);

/********** EMULATED ENTRY POINTS **********/

void FFP_Begin(GLenum mode);
void FFP_End(void);
void FFP_Vertex2f(GLfloat x, GLfloat y);
void FFP_Vertex2fv(const GLfloat* v);
void FFP_Vertex3f(GLfloat x, GLfloat y, GLfloat z);
void FFP_Vertex3fv(const GLfloat* v);
void FFP_TexCoord2f(GLfloat s, GLfloat t);
void FFP_TexCoord2fv(const GLfloat* v);
void FFP_MultiTexCoord2f(GLenum unit, GLfloat s, GLfloat t);
void FFP_Color3f(GLfloat r, GLfloat g, GLfloat b);
void FFP_Color4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void FFP_Color4fv(const GLfloat* v);
void FFP_Color4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a);
void FFP_Normal3f(GLfloat x, GLfloat y, GLfloat z);
void FFP_Normal3fv(const GLfloat* v);

void FFP_MatrixMode(GLenum mode);
void FFP_LoadIdentity(void);
void FFP_PushMatrix(void);
void FFP_PopMatrix(void);
void FFP_LoadMatrixf(const GLfloat* m);
void FFP_MultMatrixf(const GLfloat* m);
void FFP_Translatef(GLfloat x, GLfloat y, GLfloat z);
void FFP_Rotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z);
void FFP_Scalef(GLfloat x, GLfloat y, GLfloat z);
void FFP_Ortho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);
void FFP_Frustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);

void FFP_Enable(GLenum cap);
void FFP_Disable(GLenum cap);
GLboolean FFP_IsEnabled(GLenum cap);
void FFP_EnableClientState(GLenum array);
void FFP_DisableClientState(GLenum array);
void FFP_ActiveTexture(GLenum unit);
void FFP_ClientActiveTexture(GLenum unit);

void FFP_TexEnvi(GLenum target, GLenum pname, GLint param);
void FFP_TexEnvf(GLenum target, GLenum pname, GLfloat param);
void FFP_TexGeni(GLenum coord, GLenum pname, GLint param);
void FFP_AlphaFunc(GLenum func, GLfloat ref);
void FFP_Fogf(GLenum pname, GLfloat param);
void FFP_Fogi(GLenum pname, GLint param);
void FFP_Fogfv(GLenum pname, const GLfloat* params);
void FFP_Lightfv(GLenum light, GLenum pname, const GLfloat* params);
void FFP_Lightf(GLenum light, GLenum pname, GLfloat param);
void FFP_LightModelfv(GLenum pname, const GLfloat* params);
void FFP_LightModeli(GLenum pname, GLint param);
void FFP_Materialfv(GLenum face, GLenum pname, const GLfloat* params);
void FFP_Materialf(GLenum face, GLenum pname, GLfloat param);
void FFP_ColorMaterial(GLenum face, GLenum mode);
void FFP_ShadeModel(GLenum mode);

void FFP_VertexPointer(GLint size, GLenum type, GLsizei stride, const void* pointer);
void FFP_NormalPointer(GLenum type, GLsizei stride, const void* pointer);
void FFP_ColorPointer(GLint size, GLenum type, GLsizei stride, const void* pointer);
void FFP_TexCoordPointer(GLint size, GLenum type, GLsizei stride, const void* pointer);
void FFP_DrawArrays(GLenum mode, GLint first, GLsizei count);
void FFP_DrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices);

void FFP_GetFloatv(GLenum pname, GLfloat* params);
void FFP_GetDoublev(GLenum pname, GLdouble* params);
void FFP_GetIntegerv(GLenum pname, GLint* params);

void FFP_TexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height,
					GLint border, GLenum format, GLenum type, const void* pixels);
void FFP_TexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height,
					GLenum format, GLenum type, const void* pixels);
void FFP_TexParameteri(GLenum target, GLenum pname, GLint param);
void FFP_TexParameterf(GLenum target, GLenum pname, GLfloat param);
void FFP_PixelStorei(GLenum pname, GLint param);
void FFP_BindTexture(GLenum target, GLuint texture);
void FFP_DeleteTextures(GLsizei n, const GLuint* textures);

void FFP_Hint(GLenum target, GLenum mode);
void FFP_LineWidth(GLfloat width);
void FFP_PolygonMode(GLenum face, GLenum mode);
void FFP_DrawBuffer(GLenum buffer);
void FFP_PushAttrib(GLbitfield mask);
void FFP_PopAttrib(void);

/********** CPU HELPERS (exposed for unit tests) **********/

// Converts one legacy texture upload to tightly packed RGBA8.
// Returns false if the format/type combination isn't supported.
bool FFP_ConvertPixelsToRGBA8(const void* src, int width, int height,
							  GLenum format, GLenum type, bool forceOpaque,
							  int unpackAlignment, uint8_t* dst);

// Column-major 4x4 helpers matching the OpenGL conventions.
void FFP_Mat4_Identity(float m[16]);
void FFP_Mat4_Multiply(const float a[16], const float b[16], float out[16]);	// out = a * b
void FFP_Mat4_Ortho(float m[16], float l, float r, float b, float t, float n, float f);
void FFP_Mat4_Frustum(float m[16], float l, float r, float b, float t, float n, float f);
void FFP_Mat4_Rotate(float m[16], float angleDegrees, float x, float y, float z);
void FFP_Mat4_NormalMatrix(const float mv[16], float out3x3[9]);

#ifdef __cplusplus
}
#endif

/********** REMAP LEGACY ENTRY POINTS **********/

#if !defined(N2_FFP_IMPLEMENTATION)

#ifdef glActiveTexture
#undef glActiveTexture
#endif

#define glBegin					FFP_Begin
#define glEnd					FFP_End
#define glVertex2f				FFP_Vertex2f
#define glVertex2fv				FFP_Vertex2fv
#define glVertex3f				FFP_Vertex3f
#define glVertex3fv				FFP_Vertex3fv
#define glTexCoord2f			FFP_TexCoord2f
#define glTexCoord2fv			FFP_TexCoord2fv
#define glMultiTexCoord2f		FFP_MultiTexCoord2f
#define glColor3f				FFP_Color3f
#define glColor4f				FFP_Color4f
#define glColor4fv				FFP_Color4fv
#define glColor4ub				FFP_Color4ub
#define glNormal3f				FFP_Normal3f
#define glNormal3fv				FFP_Normal3fv

#define glMatrixMode			FFP_MatrixMode
#define glLoadIdentity			FFP_LoadIdentity
#define glPushMatrix			FFP_PushMatrix
#define glPopMatrix				FFP_PopMatrix
#define glLoadMatrixf			FFP_LoadMatrixf
#define glMultMatrixf			FFP_MultMatrixf
#define glTranslatef			FFP_Translatef
#define glRotatef				FFP_Rotatef
#define glScalef				FFP_Scalef
#define glOrtho					FFP_Ortho
#define glFrustum				FFP_Frustum

#define glEnable				FFP_Enable
#define glDisable				FFP_Disable
#define glIsEnabled				FFP_IsEnabled
#define glEnableClientState		FFP_EnableClientState
#define glDisableClientState	FFP_DisableClientState
#define glActiveTexture			FFP_ActiveTexture
#define glClientActiveTexture	FFP_ClientActiveTexture

#define glTexEnvi				FFP_TexEnvi
#define glTexEnvf				FFP_TexEnvf
#define glTexGeni				FFP_TexGeni
#define glAlphaFunc				FFP_AlphaFunc
#define glFogf					FFP_Fogf
#define glFogi					FFP_Fogi
#define glFogfv					FFP_Fogfv
#define glLightfv				FFP_Lightfv
#define glLightf				FFP_Lightf
#define glLightModelfv			FFP_LightModelfv
#define glLightModeli			FFP_LightModeli
#define glMaterialfv			FFP_Materialfv
#define glMaterialf				FFP_Materialf
#define glColorMaterial			FFP_ColorMaterial
#define glShadeModel			FFP_ShadeModel

#define glVertexPointer			FFP_VertexPointer
#define glNormalPointer			FFP_NormalPointer
#define glColorPointer			FFP_ColorPointer
#define glTexCoordPointer		FFP_TexCoordPointer
#define glDrawArrays			FFP_DrawArrays
#define glDrawElements			FFP_DrawElements

#define glGetFloatv				FFP_GetFloatv
#define glGetDoublev			FFP_GetDoublev
#define glGetIntegerv			FFP_GetIntegerv

#define glTexImage2D			FFP_TexImage2D
#define glTexSubImage2D			FFP_TexSubImage2D
#define glTexParameteri			FFP_TexParameteri
#define glTexParameterf			FFP_TexParameterf
#define glPixelStorei			FFP_PixelStorei
#define glBindTexture			FFP_BindTexture
#define glDeleteTextures		FFP_DeleteTextures

#define glHint					FFP_Hint
#define glLineWidth				FFP_LineWidth
#define glPolygonMode			FFP_PolygonMode
#define glDrawBuffer			FFP_DrawBuffer
#define glPushAttrib			FFP_PushAttrib
#define glPopAttrib				FFP_PopAttrib

#endif // !N2_FFP_IMPLEMENTATION
