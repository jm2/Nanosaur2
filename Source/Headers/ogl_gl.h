//
// ogl_gl.h
// Cross-platform OpenGL header for Nanosaur 2.
//
// The game renders through a shader-based emulation of the OpenGL 1.x fixed
// function pipeline (see ogl_ffp.h) that runs on:
//   - OpenGL ES 3.0 (Android, iOS via ANGLE/Metal, tvOS, optional Linux GLES3)
//   - Desktop OpenGL 3.3 Core (Windows, Linux) / 4.1 Core (macOS)
//
// This header pulls in the right platform GL header, loads post-1.1 entry
// points at runtime where the platform doesn't export them (Windows, Linux
// desktop), and defines the legacy enums that ES/Core headers omit.
//

#pragma once

#include <SDL3/SDL.h>
#include <stdbool.h>

#if defined(__ANDROID__) || defined(__IOS__) || defined(__TVOS__) || defined(N2_USE_GLES3)
	#define N2_GLES3 1
#else
	#define N2_GLES3 0
#endif

#if N2_GLES3
	#define N2_USE_GL_LOADER 0
	#if defined(N2_IOS_ANGLE)
		#include <GLES3/gl3.h>
	#elif defined(__IOS__) || defined(__TVOS__)
		#include <OpenGLES/ES3/gl.h>
		#include <OpenGLES/ES3/glext.h>
	#else
		#include <GLES3/gl3.h>
	#endif
#elif defined(__APPLE__)
	#define N2_USE_GL_LOADER 0
	#define GL_SILENCE_DEPRECATION 1
	#include <OpenGL/gl3.h>
#else
	#define N2_USE_GL_LOADER 1
	#include <SDL3/SDL_opengl.h>
#endif

/****************************************************************************/
/* LEGACY ENUMS                                                             */
/* OpenGL ES 3.0 and Core profile headers omit the fixed-function enums the */
/* game code uses. Values are the Khronos registry values.                  */
/****************************************************************************/

#ifndef GL_QUADS
#define GL_QUADS						0x0007
#endif
#ifndef GL_QUAD_STRIP
#define GL_QUAD_STRIP					0x0008
#endif
#ifndef GL_POLYGON
#define GL_POLYGON						0x0009
#endif

#ifndef GL_MATRIX_MODE
#define GL_MATRIX_MODE					0x0BA0
#endif
#ifndef GL_MODELVIEW
#define GL_MODELVIEW					0x1700
#endif
#ifndef GL_PROJECTION
#define GL_PROJECTION					0x1701
#endif
#ifndef GL_TEXTURE
#define GL_TEXTURE						0x1702
#endif
#ifndef GL_MODELVIEW_MATRIX
#define GL_MODELVIEW_MATRIX				0x0BA6
#endif
#ifndef GL_PROJECTION_MATRIX
#define GL_PROJECTION_MATRIX			0x0BA7
#endif
#ifndef GL_TEXTURE_MATRIX
#define GL_TEXTURE_MATRIX				0x0BA8
#endif
#ifndef GL_CURRENT_COLOR
#define GL_CURRENT_COLOR				0x0B00
#endif
#ifndef GL_MAX_TEXTURE_UNITS
#define GL_MAX_TEXTURE_UNITS			0x84E2
#endif
#ifndef GL_STACK_OVERFLOW
#define GL_STACK_OVERFLOW				0x0503
#endif
#ifndef GL_STACK_UNDERFLOW
#define GL_STACK_UNDERFLOW				0x0504
#endif

#ifndef GL_LIGHTING
#define GL_LIGHTING						0x0B50
#endif
#ifndef GL_LIGHT0
#define GL_LIGHT0						0x4000
#endif
#ifndef GL_LIGHT1
#define GL_LIGHT1						0x4001
#endif
#ifndef GL_LIGHT2
#define GL_LIGHT2						0x4002
#endif
#ifndef GL_LIGHT3
#define GL_LIGHT3						0x4003
#endif
#ifndef GL_LIGHT4
#define GL_LIGHT4						0x4004
#endif
#ifndef GL_LIGHT5
#define GL_LIGHT5						0x4005
#endif
#ifndef GL_LIGHT6
#define GL_LIGHT6						0x4006
#endif
#ifndef GL_LIGHT7
#define GL_LIGHT7						0x4007
#endif
#ifndef GL_AMBIENT
#define GL_AMBIENT						0x1200
#endif
#ifndef GL_DIFFUSE
#define GL_DIFFUSE						0x1201
#endif
#ifndef GL_SPECULAR
#define GL_SPECULAR						0x1202
#endif
#ifndef GL_POSITION
#define GL_POSITION						0x1203
#endif
#ifndef GL_EMISSION
#define GL_EMISSION						0x1600
#endif
#ifndef GL_SHININESS
#define GL_SHININESS					0x1601
#endif
#ifndef GL_AMBIENT_AND_DIFFUSE
#define GL_AMBIENT_AND_DIFFUSE			0x1602
#endif
#ifndef GL_LIGHT_MODEL_TWO_SIDE
#define GL_LIGHT_MODEL_TWO_SIDE			0x0B52
#endif
#ifndef GL_LIGHT_MODEL_AMBIENT
#define GL_LIGHT_MODEL_AMBIENT			0x0B53
#endif
#ifndef GL_LIGHT_MODEL_LOCAL_VIEWER
#define GL_LIGHT_MODEL_LOCAL_VIEWER		0x0B51
#endif
#ifndef GL_COLOR_MATERIAL
#define GL_COLOR_MATERIAL				0x0B57
#endif
#ifndef GL_NORMALIZE
#define GL_NORMALIZE					0x0BA1
#endif
#ifndef GL_RESCALE_NORMAL
#define GL_RESCALE_NORMAL				0x803A
#endif

#ifndef GL_FOG
#define GL_FOG							0x0B60
#endif
#ifndef GL_FOG_DENSITY
#define GL_FOG_DENSITY					0x0B62
#endif
#ifndef GL_FOG_START
#define GL_FOG_START					0x0B63
#endif
#ifndef GL_FOG_END
#define GL_FOG_END						0x0B64
#endif
#ifndef GL_FOG_MODE
#define GL_FOG_MODE						0x0B65
#endif
#ifndef GL_FOG_COLOR
#define GL_FOG_COLOR					0x0B66
#endif
#ifndef GL_FOG_HINT
#define GL_FOG_HINT						0x0C54
#endif
#ifndef GL_EXP
#define GL_EXP							0x0800
#endif
#ifndef GL_EXP2
#define GL_EXP2							0x0801
#endif
#ifndef GL_PERSPECTIVE_CORRECTION_HINT
#define GL_PERSPECTIVE_CORRECTION_HINT	0x0C50
#endif
#ifndef GL_TRANSFORM_HINT_APPLE
#define GL_TRANSFORM_HINT_APPLE			0x85B1
#endif

#ifndef GL_ALPHA_TEST
#define GL_ALPHA_TEST					0x0BC0
#endif

#ifndef GL_TEXTURE_1D
#define GL_TEXTURE_1D					0x0DE0
#endif
#ifndef GL_TEXTURE_ENV
#define GL_TEXTURE_ENV					0x2300
#endif
#ifndef GL_TEXTURE_ENV_MODE
#define GL_TEXTURE_ENV_MODE				0x2200
#endif
#ifndef GL_TEXTURE_ENV_COLOR
#define GL_TEXTURE_ENV_COLOR			0x2201
#endif
#ifndef GL_MODULATE
#define GL_MODULATE						0x2100
#endif
#ifndef GL_DECAL
#define GL_DECAL						0x2101
#endif
#ifndef GL_ADD
#define GL_ADD							0x0104
#endif
#ifndef GL_COMBINE
#define GL_COMBINE						0x8570
#endif
#ifndef GL_COMBINE_RGB
#define GL_COMBINE_RGB					0x8571
#endif
#ifndef GL_COMBINE_ALPHA
#define GL_COMBINE_ALPHA				0x8572
#endif
#ifndef GL_ADD_SIGNED
#define GL_ADD_SIGNED					0x8574
#endif
#ifndef GL_CLAMP
#define GL_CLAMP						0x2900
#endif
#ifndef GL_S
#define GL_S							0x2000
#endif
#ifndef GL_T
#define GL_T							0x2001
#endif
#ifndef GL_R
#define GL_R							0x2002
#endif
#ifndef GL_Q
#define GL_Q							0x2003
#endif
#ifndef GL_TEXTURE_GEN_S
#define GL_TEXTURE_GEN_S				0x0C60
#endif
#ifndef GL_TEXTURE_GEN_T
#define GL_TEXTURE_GEN_T				0x0C61
#endif
#ifndef GL_TEXTURE_GEN_R
#define GL_TEXTURE_GEN_R				0x0C62
#endif
#ifndef GL_TEXTURE_GEN_Q
#define GL_TEXTURE_GEN_Q				0x0C63
#endif
#ifndef GL_TEXTURE_GEN_MODE
#define GL_TEXTURE_GEN_MODE				0x2500
#endif
#ifndef GL_SPHERE_MAP
#define GL_SPHERE_MAP					0x2402
#endif
#ifndef GL_OBJECT_LINEAR
#define GL_OBJECT_LINEAR				0x2401
#endif
#ifndef GL_EYE_LINEAR
#define GL_EYE_LINEAR					0x2400
#endif

#ifndef GL_VERTEX_ARRAY
#define GL_VERTEX_ARRAY					0x8074
#endif
#ifndef GL_NORMAL_ARRAY
#define GL_NORMAL_ARRAY					0x8075
#endif
#ifndef GL_COLOR_ARRAY
#define GL_COLOR_ARRAY					0x8076
#endif
#ifndef GL_TEXTURE_COORD_ARRAY
#define GL_TEXTURE_COORD_ARRAY			0x8078
#endif

#ifndef GL_LINE_STIPPLE
#define GL_LINE_STIPPLE					0x0B24
#endif
#ifndef GL_LINE_SMOOTH
#define GL_LINE_SMOOTH					0x0B20
#endif
#ifndef GL_POINT_SMOOTH
#define GL_POINT_SMOOTH					0x0B10
#endif
#ifndef GL_POLYGON_SMOOTH
#define GL_POLYGON_SMOOTH				0x0B41
#endif
#ifndef GL_COLOR_LOGIC_OP
#define GL_COLOR_LOGIC_OP				0x0BF2
#endif
#ifndef GL_MULTISAMPLE
#define GL_MULTISAMPLE					0x809D
#endif
#ifndef GL_LINE
#define GL_LINE							0x1B01
#endif
#ifndef GL_FILL
#define GL_FILL							0x1B02
#endif
#ifndef GL_BACK_LEFT
#define GL_BACK_LEFT					0x0402
#endif
#ifndef GL_BACK_RIGHT
#define GL_BACK_RIGHT					0x0403
#endif
#ifndef GL_ALL_ATTRIB_BITS
#define GL_ALL_ATTRIB_BITS				0xFFFFFFFF
#endif
#ifndef GL_UNPACK_CLIENT_STORAGE_APPLE
#define GL_UNPACK_CLIENT_STORAGE_APPLE	0x85B2
#endif

#ifndef GL_TEXTURE0_ARB
#define GL_TEXTURE0_ARB					GL_TEXTURE0
#endif
#ifndef GL_TEXTURE1_ARB
#define GL_TEXTURE1_ARB					GL_TEXTURE1
#endif

#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT	0x84FF
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT	0x84FE
#endif

// Legacy pixel formats that appear in on-disk BG3D/terrain data.
#ifndef GL_BGR
#define GL_BGR							0x80E0
#endif
#ifndef GL_BGRA
#define GL_BGRA							0x80E1
#endif
#ifndef GL_RGB5
#define GL_RGB5							0x8050
#endif
#ifndef GL_LUMINANCE
#define GL_LUMINANCE					0x1909
#endif
#ifndef GL_LUMINANCE_ALPHA
#define GL_LUMINANCE_ALPHA				0x190A
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8
#define GL_UNSIGNED_INT_8_8_8_8			0x8035
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
#define GL_UNSIGNED_INT_8_8_8_8_REV		0x8367
#endif
#ifndef GL_UNSIGNED_SHORT_1_5_5_5_REV
#define GL_UNSIGNED_SHORT_1_5_5_5_REV	0x8366
#endif
#ifndef GL_UNSIGNED_SHORT_4_4_4_4_REV
#define GL_UNSIGNED_SHORT_4_4_4_4_REV	0x8365
#endif

/****************************************************************************/
/* DYNAMIC LOADER (Windows / Linux desktop)                                 */
/****************************************************************************/

#if N2_USE_GL_LOADER

#define N2_GL_PROC_LIST(X)                                                    \
	X(PFNGLACTIVETEXTUREPROC,				glActiveTexture)                  \
	X(PFNGLGENBUFFERSPROC,					glGenBuffers)                     \
	X(PFNGLDELETEBUFFERSPROC,				glDeleteBuffers)                  \
	X(PFNGLBINDBUFFERPROC,					glBindBuffer)                     \
	X(PFNGLBUFFERDATAPROC,					glBufferData)                     \
	X(PFNGLBUFFERSUBDATAPROC,				glBufferSubData)                  \
	X(PFNGLGENVERTEXARRAYSPROC,				glGenVertexArrays)                \
	X(PFNGLDELETEVERTEXARRAYSPROC,			glDeleteVertexArrays)             \
	X(PFNGLBINDVERTEXARRAYPROC,				glBindVertexArray)                \
	X(PFNGLENABLEVERTEXATTRIBARRAYPROC,		glEnableVertexAttribArray)        \
	X(PFNGLDISABLEVERTEXATTRIBARRAYPROC,	glDisableVertexAttribArray)       \
	X(PFNGLVERTEXATTRIBPOINTERPROC,			glVertexAttribPointer)            \
	X(PFNGLVERTEXATTRIB4FPROC,				glVertexAttrib4f)                 \
	X(PFNGLVERTEXATTRIB4FVPROC,				glVertexAttrib4fv)                \
	X(PFNGLCREATESHADERPROC,				glCreateShader)                   \
	X(PFNGLDELETESHADERPROC,				glDeleteShader)                   \
	X(PFNGLSHADERSOURCEPROC,				glShaderSource)                   \
	X(PFNGLCOMPILESHADERPROC,				glCompileShader)                  \
	X(PFNGLGETSHADERIVPROC,					glGetShaderiv)                    \
	X(PFNGLGETSHADERINFOLOGPROC,			glGetShaderInfoLog)               \
	X(PFNGLCREATEPROGRAMPROC,				glCreateProgram)                  \
	X(PFNGLDELETEPROGRAMPROC,				glDeleteProgram)                  \
	X(PFNGLATTACHSHADERPROC,				glAttachShader)                   \
	X(PFNGLBINDATTRIBLOCATIONPROC,			glBindAttribLocation)             \
	X(PFNGLLINKPROGRAMPROC,					glLinkProgram)                    \
	X(PFNGLUSEPROGRAMPROC,					glUseProgram)                     \
	X(PFNGLGETPROGRAMIVPROC,				glGetProgramiv)                   \
	X(PFNGLGETPROGRAMINFOLOGPROC,			glGetProgramInfoLog)              \
	X(PFNGLGETUNIFORMLOCATIONPROC,			glGetUniformLocation)             \
	X(PFNGLUNIFORM1IPROC,					glUniform1i)                      \
	X(PFNGLUNIFORM1FPROC,					glUniform1f)                      \
	X(PFNGLUNIFORM4FVPROC,					glUniform4fv)                     \
	X(PFNGLUNIFORMMATRIX3FVPROC,			glUniformMatrix3fv)               \
	X(PFNGLUNIFORMMATRIX4FVPROC,			glUniformMatrix4fv)               \
	X(PFNGLGETSTRINGIPROC,					glGetStringi)

#ifdef __cplusplus
extern "C" {
#endif

#define N2_GL_DECLARE_PROC(type, name) extern type n2_##name;
N2_GL_PROC_LIST(N2_GL_DECLARE_PROC)
#undef N2_GL_DECLARE_PROC

#ifdef __cplusplus
}
#endif

#define glActiveTexture				n2_glActiveTexture
#define glGenBuffers				n2_glGenBuffers
#define glDeleteBuffers				n2_glDeleteBuffers
#define glBindBuffer				n2_glBindBuffer
#define glBufferData				n2_glBufferData
#define glBufferSubData				n2_glBufferSubData
#define glGenVertexArrays			n2_glGenVertexArrays
#define glDeleteVertexArrays		n2_glDeleteVertexArrays
#define glBindVertexArray			n2_glBindVertexArray
#define glEnableVertexAttribArray	n2_glEnableVertexAttribArray
#define glDisableVertexAttribArray	n2_glDisableVertexAttribArray
#define glVertexAttribPointer		n2_glVertexAttribPointer
#define glVertexAttrib4f			n2_glVertexAttrib4f
#define glVertexAttrib4fv			n2_glVertexAttrib4fv
#define glCreateShader				n2_glCreateShader
#define glDeleteShader				n2_glDeleteShader
#define glShaderSource				n2_glShaderSource
#define glCompileShader				n2_glCompileShader
#define glGetShaderiv				n2_glGetShaderiv
#define glGetShaderInfoLog			n2_glGetShaderInfoLog
#define glCreateProgram				n2_glCreateProgram
#define glDeleteProgram				n2_glDeleteProgram
#define glAttachShader				n2_glAttachShader
#define glBindAttribLocation		n2_glBindAttribLocation
#define glLinkProgram				n2_glLinkProgram
#define glUseProgram				n2_glUseProgram
#define glGetProgramiv				n2_glGetProgramiv
#define glGetProgramInfoLog			n2_glGetProgramInfoLog
#define glGetUniformLocation		n2_glGetUniformLocation
#define glUniform1i					n2_glUniform1i
#define glUniform1f					n2_glUniform1f
#define glUniform4fv				n2_glUniform4fv
#define glUniformMatrix3fv			n2_glUniformMatrix3fv
#define glUniformMatrix4fv			n2_glUniformMatrix4fv
#define glGetStringi				n2_glGetStringi

#endif // N2_USE_GL_LOADER

#ifdef __cplusplus
extern "C" {
#endif

// Resolves the dynamically-loaded entry points (no-op where linked directly).
// Must be called with a current context. Returns false if a symbol is missing.
bool OGL_LoadFunctions(void);

#ifdef __cplusplus
}
#endif

/****************************************************************************/
/* FIXED-FUNCTION EMULATION                                                 */
/****************************************************************************/

#include "ogl_ffp.h"
