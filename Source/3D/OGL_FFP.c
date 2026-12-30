//
// OGL_FFP.c
// OpenGL 1.x fixed-function pipeline emulation on OpenGL ES 3.0 / GL 3.3 Core.
// See ogl_ffp.h for the rationale and the supported feature set.
//
// Supported:
//   - glBegin/glEnd immediate mode (points, lines, line strips/loops,
//     triangles, strips, fans, quads, quad strips, polygons)
//   - client-side vertex/normal/color/texcoord arrays with glDrawArrays and
//     glDrawElements (streamed, or cached for static geometry)
//   - modelview/projection/texture matrix stacks
//   - per-vertex lighting: up to FFP_MAX_SHADER_LIGHTS directional or point
//     lights (no attenuation, no specular), scene ambient, color material,
//     normalize/rescale normal, two-sided lighting
//   - linear/exp/exp2 fog (eye-space depth, computed per vertex)
//   - alpha test with every comparison function
//   - two texture units with MODULATE/REPLACE/DECAL/ADD environments and
//     GL_COMBINE with MODULATE/REPLACE/ADD for RGB and alpha
//   - GL_SPHERE_MAP texture coordinate generation
//   - texture uploads in legacy packed formats (BGRA, 8888_REV, 1555_REV,
//     luminance/alpha), converted to RGBA8
//

#define N2_FFP_IMPLEMENTATION 1
#include "ogl_gl.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/****************************/
/*    CONSTANTS             */
/****************************/

enum
{
	ATTR_POSITION	= 0,
	ATTR_NORMAL		= 1,
	ATTR_COLOR		= 2,
	ATTR_TEXCOORD0	= 3,
	ATTR_TEXCOORD1	= 4,
	NUM_ATTRS
};

#define MODELVIEW_STACK_DEPTH	32
#define PROJECTION_STACK_DEPTH	8
#define TEXTURE_STACK_DEPTH		8
#define ATTRIB_STACK_DEPTH		4

#define INITIAL_STREAM_VBO_BYTES	(4u * 1024u * 1024u)
#define INITIAL_STREAM_EBO_BYTES	(1u * 1024u * 1024u)

#define MAX_PROGRAMS			256

		/* TEXTURE ENVIRONMENT OPS (2 BITS EACH IN PROGRAM KEY) */

enum { ENV_RGB_MODULATE = 0, ENV_RGB_REPLACE = 1, ENV_RGB_ADD = 2, ENV_RGB_DECAL = 3 };
enum { ENV_A_MODULATE = 0, ENV_A_REPLACE = 1, ENV_A_ADD = 2, ENV_A_KEEP = 3 };

		/* COLOR MATERIAL MODES (3 BITS IN PROGRAM KEY) */

enum { CM_NONE = 0, CM_AMBIENT = 1, CM_DIFFUSE = 2, CM_AMBIENT_AND_DIFFUSE = 3, CM_EMISSION = 4 };

		/* PROGRAM KEY LAYOUT */

#define KEY_TEX0			(1u << 0)
#define KEY_ENV0_SHIFT		1			// 4 bits: rgb op (2) | alpha op (2)
#define KEY_TEXGEN0			(1u << 5)
#define KEY_TEX1			(1u << 6)
#define KEY_ENV1_SHIFT		7			// 4 bits
#define KEY_TEXGEN1			(1u << 11)
#define KEY_LIGHTING		(1u << 12)
#define KEY_TWO_SIDE		(1u << 13)
#define KEY_CM_SHIFT		14			// 3 bits
#define KEY_NORMALIZE		(1u << 17)
#define KEY_FOG				(1u << 18)
#define KEY_FOGMODE_SHIFT	19			// 2 bits: 0 linear, 1 exp, 2 exp2
#define KEY_ALPHATEST		(1u << 21)

/****************************/
/*    TYPES                 */
/****************************/

typedef struct
{
	GLint			size;
	GLenum			type;
	GLsizei			stride;
	const void*		pointer;
	bool			enabled;
} ClientArray;

typedef struct
{
	float			ambient[4];
	float			diffuse[4];
	float			specular[4];
	float			position[4];			// eye space (directional lights are normalized)
	bool			enabled;
} Light;

typedef struct
{
	GLenum			envMode;
	GLenum			combineRGB;
	GLenum			combineAlpha;
	bool			enabled2D;
	bool			genS, genT;
	GLenum			genModeS, genModeT;
	float			currentTexCoord[4];
	GLuint			boundTexture;
} TexUnit;

typedef struct
{
	bool			lighting;
	bool			colorMaterial;
	bool			normalize;
	bool			rescaleNormal;
	bool			fog;
	bool			alphaTest;
	bool			twoSide;

	Light			lights[FFP_MAX_LIGHTS];
	float			lightModelAmbient[4];

	float			matAmbient[4];
	float			matDiffuse[4];
	float			matSpecular[4];
	float			matEmission[4];
	float			matShininess;
	GLenum			colorMaterialMode;

	GLenum			fogMode;
	float			fogDensity;
	float			fogStart;
	float			fogEnd;
	float			fogColor[4];

	GLenum			alphaFunc;
	float			alphaRef;

	TexUnit			tex[FFP_MAX_TEXTURE_UNITS];
	int				activeUnit;
	int				clientActiveUnit;

	float			color[4];
	float			normal[3];

	GLenum			matrixMode;
} FFPState;

typedef struct
{
	FFPState		ffp;
	GLboolean		blend, depthTest, cullFace, scissorTest, depthMask;
	GLboolean		colorMask[4];
	GLint			blendSrc, blendDst;
	GLint			viewport[4];
} AttribSnapshot;

typedef struct
{
	uint32_t		key;
	GLuint			program;

	GLint			uMVP, uMV, uNormalMatrix, uTexMatrix[FFP_MAX_TEXTURE_UNITS];
	GLint			uNumLights, uLightPosition, uLightAmbient, uLightDiffuse;
	GLint			uSceneAmbient, uMatAmbient, uMatDiffuse, uMatEmission;
	GLint			uFogParams, uFogColor;
	GLint			uAlphaRef, uAlphaFunc;

	uint32_t		sMatrices, sTexMatrices, sLights, sFog, sAlpha;
} Program;

typedef struct
{
	float			x, y, z;
	float			nx, ny, nz;
	float			r, g, b, a;
	float			s0, t0;
	float			s1, t1;
} ImmVertex;

typedef struct
{
	const void*		owner;
	uint32_t		version;
	const void*		pointers[NUM_ATTRS];
	GLint			sizes[NUM_ATTRS];
	GLenum			types[NUM_ATTRS];
	GLsizei			strides[NUM_ATTRS];
	size_t			offsets[NUM_ATTRS];
	uint32_t		arrayMask;
	const void*		indices;
	GLsizei			indexCount;
	GLenum			indexType;
	GLenum			mode;
	GLuint			vbo, ebo;
	GLenum			gpuIndexType;
	GLsizei			gpuIndexCount;
	GLenum			gpuMode;
} StaticEntry;

/****************************/
/*    VARIABLES             */
/****************************/

static bool			gFFPInitialized = false;
static FFPState		gState;

static float		gModelviewStack[MODELVIEW_STACK_DEPTH][16];
static float		gProjectionStack[PROJECTION_STACK_DEPTH][16];
static float		gTextureStack[FFP_MAX_TEXTURE_UNITS][TEXTURE_STACK_DEPTH][16];
static int			gModelviewDepth = 0;
static int			gProjectionDepth = 0;
static int			gTextureDepth[FFP_MAX_TEXTURE_UNITS] = {0};

static uint32_t		gSerialMatrices = 1;			// modelview or projection changed
static uint32_t		gSerialTexMatrices = 1;
static uint32_t		gSerialLights = 1;				// lights, light model or material changed
static uint32_t		gSerialFog = 1;
static uint32_t		gSerialAlpha = 1;

static uint32_t		gDerivedSerial = 0;				// serial of gMVP/gNormalMatrix
static float		gMVP[16];
static float		gNormalMatrix[9];

static ClientArray	gVertexArray, gNormalArray, gColorArray;
static ClientArray	gTexCoordArray[FFP_MAX_TEXTURE_UNITS];

static AttribSnapshot	gAttribStack[ATTRIB_STACK_DEPTH];
static int				gAttribDepth = 0;

		/* IMMEDIATE MODE */

static bool			gInBeginEnd = false;
static GLenum		gImmMode = 0;
static ImmVertex*	gImmVerts = NULL;
static size_t		gImmCount = 0;
static size_t		gImmCapacity = 0;
static ImmVertex*	gImmExpanded = NULL;
static size_t		gImmExpandedCapacity = 0;

		/* GL OBJECTS */

static GLuint		gVAO = 0;
static GLuint		gStreamVBO = 0;
static GLuint		gStreamEBO = 0;
static size_t		gStreamVBOCapacity = 0, gStreamVBOOffset = 0;
static size_t		gStreamEBOCapacity = 0, gStreamEBOOffset = 0;
static GLuint		gBoundArrayBuffer = 0;
static GLuint		gBoundElementBuffer = 0;
static bool			gAttribEnabled[NUM_ATTRS];
static float		gAttribConstant[NUM_ATTRS][4];
static bool			gAttribConstantValid[NUM_ATTRS];

static Program		gPrograms[MAX_PROGRAMS];
static int			gNumPrograms = 0;
static Program*		gCurrentProgram = NULL;

static uint8_t*		gScratch = NULL;			// vertex staging & texture conversion
static size_t		gScratchCapacity = 0;
static uint8_t*		gIndexScratch = NULL;		// rebased/expanded index lists
static size_t		gIndexScratchCapacity = 0;

		/* STATIC GEOMETRY CACHE */

static StaticEntry*	gStaticTable = NULL;			// open addressing, linear probing
static size_t		gStaticCapacity = 0;
static size_t		gStaticCount = 0;
static const void*	gPendingStaticOwner = NULL;
static uint32_t		gPendingStaticVersion = 0;

		/* CAPS & MISC */

static float		gLineWidthRange[2] = {1, 1};
static int			gUnpackAlignment = 4;
static GLenum		gUnknownCaps[32];
static bool			gUnknownCapsState[32];
static int			gNumUnknownCaps = 0;
static char			gBackendName[128] = "";

static FFPFrameStats	gStats;

/****************************/
/*    MATRIX STACKS         */
/****************************/

static float* CurrentMatrix(void)
{
	switch (gState.matrixMode)
	{
		case GL_PROJECTION:
			return gProjectionStack[gProjectionDepth];

		case GL_TEXTURE:
			return gTextureStack[gState.activeUnit][gTextureDepth[gState.activeUnit]];

		case GL_MODELVIEW:
		default:
			return gModelviewStack[gModelviewDepth];
	}
}

static void CurrentMatrixChanged(void)
{
	if (gState.matrixMode == GL_TEXTURE)
		gSerialTexMatrices++;
	else
		gSerialMatrices++;
}

static const float* TopModelview(void)
{
	return gModelviewStack[gModelviewDepth];
}

static void TransformPoint4(const float m[16], const float in[4], float out[4])
{
	float r[4];
	for (int row = 0; row < 4; row++)
	{
		r[row] = m[0*4+row]*in[0] + m[1*4+row]*in[1] + m[2*4+row]*in[2] + m[3*4+row]*in[3];
	}
	memcpy(out, r, sizeof(r));
}

/****************************/
/*    SCRATCH MEMORY        */
/****************************/

static void* Scratch(size_t bytes)
{
	if (bytes > gScratchCapacity)
	{
		size_t newCap = gScratchCapacity ? gScratchCapacity : 65536;
		while (newCap < bytes)
			newCap *= 2;
		uint8_t* p = (uint8_t*) realloc(gScratch, newCap);
		if (!p)
			return NULL;
		gScratch = p;
		gScratchCapacity = newCap;
	}
	return gScratch;
}

/****************************/
/*    DEFAULT STATE         */
/****************************/

static void ResetState(void)
{
	memset(&gState, 0, sizeof(gState));

	for (int i = 0; i < FFP_MAX_LIGHTS; i++)
	{
		Light* l = &gState.lights[i];
		l->ambient[3] = 1.0f;
		if (i == 0)
		{
			l->diffuse[0] = l->diffuse[1] = l->diffuse[2] = l->diffuse[3] = 1.0f;
			l->specular[0] = l->specular[1] = l->specular[2] = l->specular[3] = 1.0f;
		}
		else
		{
			l->diffuse[3] = 1.0f;
			l->specular[3] = 1.0f;
		}
		l->position[2] = 1.0f;		// (0,0,1,0)
	}

	gState.lightModelAmbient[0] = gState.lightModelAmbient[1] = gState.lightModelAmbient[2] = 0.2f;
	gState.lightModelAmbient[3] = 1.0f;

	gState.matAmbient[0] = gState.matAmbient[1] = gState.matAmbient[2] = 0.2f;
	gState.matAmbient[3] = 1.0f;
	gState.matDiffuse[0] = gState.matDiffuse[1] = gState.matDiffuse[2] = 0.8f;
	gState.matDiffuse[3] = 1.0f;
	gState.matSpecular[3] = 1.0f;
	gState.matEmission[3] = 1.0f;
	gState.colorMaterialMode = GL_AMBIENT_AND_DIFFUSE;

	gState.fogMode = GL_EXP;
	gState.fogDensity = 1.0f;
	gState.fogStart = 0.0f;
	gState.fogEnd = 1.0f;

	gState.alphaFunc = GL_ALWAYS;
	gState.alphaRef = 0.0f;

	for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
	{
		gState.tex[u].envMode = GL_MODULATE;
		gState.tex[u].combineRGB = GL_MODULATE;
		gState.tex[u].combineAlpha = GL_MODULATE;
		gState.tex[u].genModeS = GL_EYE_LINEAR;
		gState.tex[u].genModeT = GL_EYE_LINEAR;
		gState.tex[u].currentTexCoord[3] = 1.0f;
	}

	gState.color[0] = gState.color[1] = gState.color[2] = gState.color[3] = 1.0f;
	gState.normal[2] = 1.0f;
	gState.matrixMode = GL_MODELVIEW;

	gModelviewDepth = 0;
	gProjectionDepth = 0;
	FFP_Mat4_Identity(gModelviewStack[0]);
	FFP_Mat4_Identity(gProjectionStack[0]);
	for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
	{
		gTextureDepth[u] = 0;
		FFP_Mat4_Identity(gTextureStack[u][0]);
	}

	memset(&gVertexArray, 0, sizeof(gVertexArray));
	memset(&gNormalArray, 0, sizeof(gNormalArray));
	memset(&gColorArray, 0, sizeof(gColorArray));
	memset(gTexCoordArray, 0, sizeof(gTexCoordArray));

	gSerialMatrices++;
	gSerialTexMatrices++;
	gSerialLights++;
	gSerialFog++;
	gSerialAlpha++;
}

/****************************/
/*    LIFECYCLE             */
/****************************/

bool FFP_Init(void)
{
	if (gFFPInitialized)
		FFP_Shutdown();

	ResetState();

	glGenVertexArrays(1, &gVAO);
	glBindVertexArray(gVAO);

	glGenBuffers(1, &gStreamVBO);
	glGenBuffers(1, &gStreamEBO);

	gStreamVBOCapacity = INITIAL_STREAM_VBO_BYTES;
	gStreamEBOCapacity = INITIAL_STREAM_EBO_BYTES;

	glBindBuffer(GL_ARRAY_BUFFER, gStreamVBO);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) gStreamVBOCapacity, NULL, GL_STREAM_DRAW);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gStreamEBO);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr) gStreamEBOCapacity, NULL, GL_STREAM_DRAW);
	gBoundArrayBuffer = gStreamVBO;
	gBoundElementBuffer = gStreamEBO;
	gStreamVBOOffset = 0;
	gStreamEBOOffset = 0;

	for (int i = 0; i < NUM_ATTRS; i++)
	{
		glDisableVertexAttribArray(i);
		gAttribEnabled[i] = false;
		gAttribConstantValid[i] = false;
	}

			/* LINE WIDTH RANGE */

	glGetFloatv(GL_ALIASED_LINE_WIDTH_RANGE, gLineWidthRange);
#if defined(__APPLE__) && !N2_GLES3
	// Forward-compatible core contexts reject widths > 1
	gLineWidthRange[0] = gLineWidthRange[1] = 1.0f;
#endif
	if (gLineWidthRange[1] < 1.0f)
		gLineWidthRange[1] = 1.0f;

	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	gUnpackAlignment = 4;

	gNumPrograms = 0;
	gCurrentProgram = NULL;
	gNumUnknownCaps = 0;
	gAttribDepth = 0;
	gInBeginEnd = false;

	const char* version = (const char*) glGetString(GL_VERSION);
	const char* renderer = (const char*) glGetString(GL_RENDERER);
	SDL_snprintf(gBackendName, sizeof(gBackendName), "%s (%s)",
				N2_GLES3 ? "OpenGL ES 3.0" : "OpenGL Core",
				version ? version : "?");
	SDL_Log("FFP: renderer \"%s\", version \"%s\"", renderer ? renderer : "?", version ? version : "?");

	memset(&gStats, 0, sizeof(gStats));

	gFFPInitialized = true;

	GLenum err = glGetError();
	if (err != GL_NO_ERROR)
	{
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "FFP_Init: GL error 0x%x", err);
		return false;
	}
	return true;
}

void FFP_Shutdown(void)
{
	if (!gFFPInitialized)
		return;

	FFP_ReleaseAllStaticArrays();

	for (int i = 0; i < gNumPrograms; i++)
	{
		if (gPrograms[i].program)
			glDeleteProgram(gPrograms[i].program);
	}
	gNumPrograms = 0;
	gCurrentProgram = NULL;
	glUseProgram(0);

	if (gStreamVBO)		glDeleteBuffers(1, &gStreamVBO);
	if (gStreamEBO)		glDeleteBuffers(1, &gStreamEBO);
	if (gVAO)			glDeleteVertexArrays(1, &gVAO);
	gStreamVBO = gStreamEBO = gVAO = 0;
	gBoundArrayBuffer = gBoundElementBuffer = 0;

	free(gImmVerts);		gImmVerts = NULL;		gImmCapacity = 0;
	free(gImmExpanded);		gImmExpanded = NULL;	gImmExpandedCapacity = 0;
	free(gScratch);			gScratch = NULL;		gScratchCapacity = 0;
	free(gIndexScratch);	gIndexScratch = NULL;	gIndexScratchCapacity = 0;
	free(gStaticTable);		gStaticTable = NULL;	gStaticCapacity = 0;		gStaticCount = 0;

	gFFPInitialized = false;
}

const char* FFP_GetBackendName(void)
{
	return gBackendName;
}

void FFP_GetFrameStats(FFPFrameStats* outStats)
{
	if (outStats)
		*outStats = gStats;
}

/****************************/
/*    BUFFER HELPERS        */
/****************************/

static void BindArrayBuffer(GLuint buffer)
{
	if (gBoundArrayBuffer != buffer)
	{
		glBindBuffer(GL_ARRAY_BUFFER, buffer);
		gBoundArrayBuffer = buffer;
	}
}

static void BindElementBuffer(GLuint buffer)
{
	if (gBoundElementBuffer != buffer)
	{
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer);
		gBoundElementBuffer = buffer;
	}
}

void FFP_BeginFrame(void)
{
	if (!gFFPInitialized)
		return;

	memset(&gStats, 0, sizeof(gStats));

	glBindVertexArray(gVAO);

	BindArrayBuffer(gStreamVBO);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) gStreamVBOCapacity, NULL, GL_STREAM_DRAW);
	BindElementBuffer(gStreamEBO);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr) gStreamEBOCapacity, NULL, GL_STREAM_DRAW);
	gStreamVBOOffset = 0;
	gStreamEBOOffset = 0;
}

// Makes sure the next uploads totalling `bytes` (each padded for alignment) fit in
// the streaming buffer, orphaning it now if not. A draw that uploads several
// attributes reserves them all first: orphaning between two of its uploads would
// discard the attributes uploaded before.
static void StreamReserve(GLenum target, size_t bytes)
{
	size_t* offset;
	size_t* capacity;

	if (target == GL_ARRAY_BUFFER)
	{
		offset = &gStreamVBOOffset;
		capacity = &gStreamVBOCapacity;
		BindArrayBuffer(gStreamVBO);
	}
	else
	{
		offset = &gStreamEBOOffset;
		capacity = &gStreamEBOCapacity;
		BindElementBuffer(gStreamEBO);
	}

	size_t aligned = (*offset + 15u) & ~(size_t)15u;
	if (aligned + bytes <= *capacity)
		return;

	if (bytes > *capacity)
	{
		size_t newCap = *capacity ? *capacity : 65536u;
		while (newCap < bytes)
			newCap *= 2u;
		*capacity = newCap;
	}
	glBufferData(target, (GLsizeiptr) *capacity, NULL, GL_STREAM_DRAW);
	*offset = 0;
}

// Appends data to a streaming buffer, orphaning it when it fills up.
// Returns the byte offset of the data within the buffer.
static size_t StreamUpload(GLenum target, const void* data, size_t bytes)
{
	GLuint buffer;
	size_t* offset;
	size_t* capacity;

	if (target == GL_ARRAY_BUFFER)
	{
		buffer = gStreamVBO;
		offset = &gStreamVBOOffset;
		capacity = &gStreamVBOCapacity;
		BindArrayBuffer(buffer);
	}
	else
	{
		buffer = gStreamEBO;
		offset = &gStreamEBOOffset;
		capacity = &gStreamEBOCapacity;
		BindElementBuffer(buffer);
	}

	size_t aligned = (*offset + 15u) & ~(size_t)15u;
	if (aligned + bytes > *capacity)
	{
		if (bytes > *capacity)
		{
			size_t newCap = *capacity ? *capacity : 65536u;
			while (newCap < bytes)
				newCap *= 2u;
			*capacity = newCap;
		}
		glBufferData(target, (GLsizeiptr) *capacity, NULL, GL_STREAM_DRAW);
		aligned = 0;
	}

	glBufferSubData(target, (GLintptr) aligned, (GLsizeiptr) bytes, data);
	*offset = aligned + bytes;
	gStats.streamedBytes += (uint32_t) bytes;
	return aligned;
}

static void SetAttribEnabled(int loc, bool enabled)
{
	if (gAttribEnabled[loc] != enabled)
	{
		if (enabled)
			glEnableVertexAttribArray(loc);
		else
			glDisableVertexAttribArray(loc);
		gAttribEnabled[loc] = enabled;
	}
	if (enabled)
		gAttribConstantValid[loc] = false;			// array overrides the generic value on some drivers
}

static void SetAttribConstant(int loc, float x, float y, float z, float w)
{
	SetAttribEnabled(loc, false);
	float* c = gAttribConstant[loc];
	if (!gAttribConstantValid[loc] || c[0] != x || c[1] != y || c[2] != z || c[3] != w)
	{
		glVertexAttrib4f(loc, x, y, z, w);
		c[0] = x; c[1] = y; c[2] = z; c[3] = w;
		gAttribConstantValid[loc] = true;
	}
}

/****************************/
/*    SHADER GENERATION     */
/****************************/

static const char* kVertexShaderBody =
	"layout(location = 0) in vec4 a_position;\n"
	"layout(location = 1) in vec3 a_normal;\n"
	"layout(location = 2) in vec4 a_color;\n"
	"layout(location = 3) in vec4 a_texcoord0;\n"
	"layout(location = 4) in vec4 a_texcoord1;\n"
	"uniform mat4 u_mvp;\n"
	"uniform mat4 u_mv;\n"
	"uniform mat3 u_normalMatrix;\n"
	"uniform mat4 u_texMatrix0;\n"
	"uniform mat4 u_texMatrix1;\n"
	"#if LIGHTING\n"
	"uniform int u_numLights;\n"
	"uniform vec4 u_lightPosition[" "4" "];\n"
	"uniform vec4 u_lightAmbient[" "4" "];\n"
	"uniform vec4 u_lightDiffuse[" "4" "];\n"
	"uniform vec4 u_sceneAmbient;\n"
	"uniform vec4 u_materialAmbient;\n"
	"uniform vec4 u_materialDiffuse;\n"
	"uniform vec4 u_materialEmission;\n"
	"#endif\n"
	"#if FOG\n"
	"uniform vec4 u_fogParams;\n"			// start, end, density, 1/(end-start)
	"out float v_fog;\n"
	"#endif\n"
	"out vec4 v_color;\n"
	"#if TWO_SIDE\n"
	"out vec4 v_backColor;\n"
	"#endif\n"
	"#if TEX0\n"
	"out vec4 v_texcoord0;\n"
	"#endif\n"
	"#if TEX1\n"
	"out vec4 v_texcoord1;\n"
	"#endif\n"
	"\n"
	"#if LIGHTING\n"
	"vec4 ComputeLighting(vec3 n, vec3 eyePos, vec4 vertexColor)\n"
	"{\n"
	"	vec4 ambient = u_materialAmbient;\n"
	"	vec4 diffuse = u_materialDiffuse;\n"
	"	vec4 emission = u_materialEmission;\n"
	"#if COLOR_MATERIAL == 1 || COLOR_MATERIAL == 3\n"
	"	ambient = vertexColor;\n"
	"#endif\n"
	"#if COLOR_MATERIAL == 2 || COLOR_MATERIAL == 3\n"
	"	diffuse = vertexColor;\n"
	"#endif\n"
	"#if COLOR_MATERIAL == 4\n"
	"	emission = vertexColor;\n"
	"#endif\n"
	"	vec3 c = emission.rgb + u_sceneAmbient.rgb * ambient.rgb;\n"
	"	for (int i = 0; i < 4; i++)\n"
	"	{\n"
	"		if (i >= u_numLights) break;\n"
	"		vec4 lp = u_lightPosition[i];\n"
	"		vec3 L = (lp.w == 0.0) ? lp.xyz : normalize(lp.xyz - eyePos * lp.w);\n"
	"		float ndl = max(dot(n, L), 0.0);\n"
	"		c += u_lightAmbient[i].rgb * ambient.rgb + ndl * u_lightDiffuse[i].rgb * diffuse.rgb;\n"
	"	}\n"
	"	return clamp(vec4(c, diffuse.a), 0.0, 1.0);\n"
	"}\n"
	"#endif\n"
	"\n"
	"#if TEXGEN0 || TEXGEN1\n"
	"vec4 SphereMap(vec3 eyePos, vec3 n)\n"
	"{\n"
	"	vec3 u = normalize(eyePos);\n"
	"	vec3 r = u - 2.0 * n * dot(n, u);\n"
	"	float m = 2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0));\n"
	"	m = max(m, 1e-6);\n"
	"	return vec4(r.x / m + 0.5, r.y / m + 0.5, 0.0, 1.0);\n"
	"}\n"
	"#endif\n"
	"\n"
	"void main()\n"
	"{\n"
	"	vec4 eyePos = u_mv * a_position;\n"
	"	gl_Position = u_mvp * a_position;\n"
	"	vec4 vertexColor = clamp(a_color, 0.0, 1.0);\n"
	"#if LIGHTING || TEXGEN0 || TEXGEN1\n"
	"	vec3 n = u_normalMatrix * a_normal;\n"
	"#if NORMALIZE\n"
	"	n *= inversesqrt(max(dot(n, n), 1e-20));\n"
	"#endif\n"
	"#endif\n"
	"#if LIGHTING\n"
	"	vec3 lightEyePos = eyePos.xyz / (eyePos.w != 0.0 ? eyePos.w : 1.0);\n"
	"	v_color = ComputeLighting(n, lightEyePos, vertexColor);\n"
	"#if TWO_SIDE\n"
	"	v_backColor = ComputeLighting(-n, lightEyePos, vertexColor);\n"
	"#endif\n"
	"#else\n"
	"	v_color = vertexColor;\n"
	"#endif\n"
	"#if TEX0\n"
	"#if TEXGEN0\n"
	"	v_texcoord0 = u_texMatrix0 * SphereMap(eyePos.xyz, n);\n"
	"#else\n"
	"	v_texcoord0 = u_texMatrix0 * a_texcoord0;\n"
	"#endif\n"
	"#endif\n"
	"#if TEX1\n"
	"#if TEXGEN1\n"
	"	v_texcoord1 = u_texMatrix1 * SphereMap(eyePos.xyz, n);\n"
	"#else\n"
	"	v_texcoord1 = u_texMatrix1 * a_texcoord1;\n"
	"#endif\n"
	"#endif\n"
	"#if FOG\n"
	"	float fogCoord = abs(eyePos.z);\n"
	"#if FOG_MODE == 0\n"
	"	v_fog = clamp((u_fogParams.y - fogCoord) * u_fogParams.w, 0.0, 1.0);\n"
	"#elif FOG_MODE == 1\n"
	"	v_fog = clamp(exp(-u_fogParams.z * fogCoord), 0.0, 1.0);\n"
	"#else\n"
	"	float fogD = u_fogParams.z * fogCoord;\n"
	"	v_fog = clamp(exp(-fogD * fogD), 0.0, 1.0);\n"
	"#endif\n"
	"#endif\n"
	"}\n";

static const char* kFragmentShaderBody =
	"in vec4 v_color;\n"
	"#if TWO_SIDE\n"
	"in vec4 v_backColor;\n"
	"#endif\n"
	"#if TEX0\n"
	"in vec4 v_texcoord0;\n"
	"uniform sampler2D u_texture0;\n"
	"#endif\n"
	"#if TEX1\n"
	"in vec4 v_texcoord1;\n"
	"uniform sampler2D u_texture1;\n"
	"#endif\n"
	"#if FOG\n"
	"in float v_fog;\n"
	"uniform vec4 u_fogColor;\n"
	"#endif\n"
	"#if ALPHA_TEST\n"
	"uniform float u_alphaRef;\n"
	"uniform int u_alphaFunc;\n"
	"#endif\n"
	"out vec4 fragColor;\n"
	"\n"
	"vec4 TexEnv(vec4 prev, vec4 tex, int rgbOp, int alphaOp)\n"
	"{\n"
	"	vec4 r;\n"
	"	if (rgbOp == 0)			r.rgb = prev.rgb * tex.rgb;\n"
	"	else if (rgbOp == 1)	r.rgb = tex.rgb;\n"
	"	else if (rgbOp == 2)	r.rgb = prev.rgb + tex.rgb;\n"
	"	else					r.rgb = mix(prev.rgb, tex.rgb, tex.a);\n"
	"	if (alphaOp == 0)		r.a = prev.a * tex.a;\n"
	"	else if (alphaOp == 1)	r.a = tex.a;\n"
	"	else if (alphaOp == 2)	r.a = prev.a + tex.a;\n"
	"	else					r.a = prev.a;\n"
	"	return clamp(r, 0.0, 1.0);\n"
	"}\n"
	"\n"
	"void main()\n"
	"{\n"
	"#if TWO_SIDE\n"
	"	vec4 c = gl_FrontFacing ? v_color : v_backColor;\n"
	"#else\n"
	"	vec4 c = v_color;\n"
	"#endif\n"
	"#if TEX0\n"
	"	c = TexEnv(c, textureProj(u_texture0, v_texcoord0.xyw), ENV0_RGB, ENV0_ALPHA);\n"
	"#endif\n"
	"#if TEX1\n"
	"	c = TexEnv(c, textureProj(u_texture1, v_texcoord1.xyw), ENV1_RGB, ENV1_ALPHA);\n"
	"#endif\n"
	"#if FOG\n"
	"	c.rgb = mix(u_fogColor.rgb, c.rgb, v_fog);\n"
	"#endif\n"
	"#if ALPHA_TEST\n"
	"	float a = c.a;\n"
	"	bool pass;\n"
	"	if (u_alphaFunc == 0)		pass = false;\n"
	"	else if (u_alphaFunc == 1)	pass = a < u_alphaRef;\n"
	"	else if (u_alphaFunc == 2)	pass = a == u_alphaRef;\n"
	"	else if (u_alphaFunc == 3)	pass = a <= u_alphaRef;\n"
	"	else if (u_alphaFunc == 4)	pass = a > u_alphaRef;\n"
	"	else if (u_alphaFunc == 5)	pass = a != u_alphaRef;\n"
	"	else if (u_alphaFunc == 6)	pass = a >= u_alphaRef;\n"
	"	else						pass = true;\n"
	"	if (!pass) discard;\n"
	"#endif\n"
	"	fragColor = c;\n"
	"}\n";

static GLuint CompileShader(GLenum type, const char* defines, const char* body)
{
#if N2_GLES3
	const char* header =
		"#version 300 es\n"
		"precision highp float;\n"
		"precision highp int;\n";
#else
	const char* header = "#version 330 core\n";
#endif

	const char* sources[3] = { header, defines, body };

	GLuint shader = glCreateShader(type);
	glShaderSource(shader, 3, sources, NULL);
	glCompileShader(shader);

	GLint ok = GL_FALSE;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char log[2048];
		GLsizei len = 0;
		glGetShaderInfoLog(shader, sizeof(log), &len, log);
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "FFP: %s shader compile failed:\n%s\n--- defines ---\n%s",
					type == GL_VERTEX_SHADER ? "vertex" : "fragment", log, defines);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

static Program* FindOrCreateProgram(uint32_t key)
{
	for (int i = 0; i < gNumPrograms; i++)
	{
		if (gPrograms[i].key == key)
			return &gPrograms[i];
	}

	if (gNumPrograms >= MAX_PROGRAMS)
	{
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "FFP: too many shader variants");
		return NULL;
	}

	char defines[512];
	SDL_snprintf(defines, sizeof(defines),
		"#define TEX0 %d\n"
		"#define ENV0_RGB %u\n"
		"#define ENV0_ALPHA %u\n"
		"#define TEXGEN0 %d\n"
		"#define TEX1 %d\n"
		"#define ENV1_RGB %u\n"
		"#define ENV1_ALPHA %u\n"
		"#define TEXGEN1 %d\n"
		"#define LIGHTING %d\n"
		"#define TWO_SIDE %d\n"
		"#define COLOR_MATERIAL %u\n"
		"#define NORMALIZE %d\n"
		"#define FOG %d\n"
		"#define FOG_MODE %u\n"
		"#define ALPHA_TEST %d\n",
		(key & KEY_TEX0) ? 1 : 0,
		(key >> KEY_ENV0_SHIFT) & 3u,
		(key >> (KEY_ENV0_SHIFT + 2)) & 3u,
		(key & KEY_TEXGEN0) ? 1 : 0,
		(key & KEY_TEX1) ? 1 : 0,
		(key >> KEY_ENV1_SHIFT) & 3u,
		(key >> (KEY_ENV1_SHIFT + 2)) & 3u,
		(key & KEY_TEXGEN1) ? 1 : 0,
		(key & KEY_LIGHTING) ? 1 : 0,
		(key & KEY_TWO_SIDE) ? 1 : 0,
		(key >> KEY_CM_SHIFT) & 7u,
		(key & KEY_NORMALIZE) ? 1 : 0,
		(key & KEY_FOG) ? 1 : 0,
		(key >> KEY_FOGMODE_SHIFT) & 3u,
		(key & KEY_ALPHATEST) ? 1 : 0);

	GLuint vs = CompileShader(GL_VERTEX_SHADER, defines, kVertexShaderBody);
	GLuint fs = CompileShader(GL_FRAGMENT_SHADER, defines, kFragmentShaderBody);
	if (!vs || !fs)
	{
		if (vs) glDeleteShader(vs);
		if (fs) glDeleteShader(fs);
		return NULL;
	}

	GLuint prog = glCreateProgram();
	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	glBindAttribLocation(prog, ATTR_POSITION, "a_position");
	glBindAttribLocation(prog, ATTR_NORMAL, "a_normal");
	glBindAttribLocation(prog, ATTR_COLOR, "a_color");
	glBindAttribLocation(prog, ATTR_TEXCOORD0, "a_texcoord0");
	glBindAttribLocation(prog, ATTR_TEXCOORD1, "a_texcoord1");
	glLinkProgram(prog);
	glDeleteShader(vs);
	glDeleteShader(fs);

	GLint ok = GL_FALSE;
	glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok)
	{
		char log[2048];
		GLsizei len = 0;
		glGetProgramInfoLog(prog, sizeof(log), &len, log);
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "FFP: program link failed:\n%s", log);
		glDeleteProgram(prog);
		return NULL;
	}

	Program* p = &gPrograms[gNumPrograms++];
	memset(p, 0, sizeof(*p));
	p->key = key;
	p->program = prog;

	p->uMVP				= glGetUniformLocation(prog, "u_mvp");
	p->uMV				= glGetUniformLocation(prog, "u_mv");
	p->uNormalMatrix	= glGetUniformLocation(prog, "u_normalMatrix");
	p->uTexMatrix[0]	= glGetUniformLocation(prog, "u_texMatrix0");
	p->uTexMatrix[1]	= glGetUniformLocation(prog, "u_texMatrix1");
	p->uNumLights		= glGetUniformLocation(prog, "u_numLights");
	p->uLightPosition	= glGetUniformLocation(prog, "u_lightPosition");
	p->uLightAmbient	= glGetUniformLocation(prog, "u_lightAmbient");
	p->uLightDiffuse	= glGetUniformLocation(prog, "u_lightDiffuse");
	p->uSceneAmbient	= glGetUniformLocation(prog, "u_sceneAmbient");
	p->uMatAmbient		= glGetUniformLocation(prog, "u_materialAmbient");
	p->uMatDiffuse		= glGetUniformLocation(prog, "u_materialDiffuse");
	p->uMatEmission		= glGetUniformLocation(prog, "u_materialEmission");
	p->uFogParams		= glGetUniformLocation(prog, "u_fogParams");
	p->uFogColor		= glGetUniformLocation(prog, "u_fogColor");
	p->uAlphaRef		= glGetUniformLocation(prog, "u_alphaRef");
	p->uAlphaFunc		= glGetUniformLocation(prog, "u_alphaFunc");

	glUseProgram(prog);
	gCurrentProgram = p;
	GLint s0 = glGetUniformLocation(prog, "u_texture0");
	GLint s1 = glGetUniformLocation(prog, "u_texture1");
	if (s0 >= 0) glUniform1i(s0, 0);
	if (s1 >= 0) glUniform1i(s1, 1);

	gStats.programsCompiled++;
	return p;
}

/****************************/
/*    DRAW STATE            */
/****************************/

static uint32_t EnvBits(const TexUnit* u)
{
	uint32_t rgb = ENV_RGB_MODULATE;
	uint32_t alpha = ENV_A_MODULATE;

	switch (u->envMode)
	{
		case GL_REPLACE:	rgb = ENV_RGB_REPLACE;	alpha = ENV_A_REPLACE;	break;
		case GL_DECAL:		rgb = ENV_RGB_DECAL;	alpha = ENV_A_KEEP;		break;
		case GL_ADD:		rgb = ENV_RGB_ADD;		alpha = ENV_A_MODULATE;	break;
		case GL_COMBINE:
			switch (u->combineRGB)
			{
				case GL_REPLACE:	rgb = ENV_RGB_REPLACE;	break;
				case GL_ADD:		rgb = ENV_RGB_ADD;		break;
				default:			rgb = ENV_RGB_MODULATE;	break;
			}
			switch (u->combineAlpha)
			{
				case GL_REPLACE:	alpha = ENV_A_REPLACE;	break;
				case GL_ADD:		alpha = ENV_A_ADD;		break;
				default:			alpha = ENV_A_MODULATE;	break;
			}
			break;
		case GL_MODULATE:
		default:
			break;
	}

	return rgb | (alpha << 2);
}

static uint32_t ComputeProgramKey(void)
{
	uint32_t key = 0;
	bool needNormal = false;

	for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
	{
		const TexUnit* tu = &gState.tex[u];
		if (!tu->enabled2D || tu->boundTexture == 0)
			continue;

		bool sphere = tu->genS && tu->genT && tu->genModeS == GL_SPHERE_MAP && tu->genModeT == GL_SPHERE_MAP;

		if (u == 0)
		{
			key |= KEY_TEX0 | (EnvBits(tu) << KEY_ENV0_SHIFT);
			if (sphere) { key |= KEY_TEXGEN0; needNormal = true; }
		}
		else
		{
			key |= KEY_TEX1 | (EnvBits(tu) << KEY_ENV1_SHIFT);
			if (sphere) { key |= KEY_TEXGEN1; needNormal = true; }
		}
	}

	if (gState.lighting)
	{
		key |= KEY_LIGHTING;
		needNormal = true;
		if (gState.twoSide)
			key |= KEY_TWO_SIDE;

		if (gState.colorMaterial)
		{
			uint32_t cm = CM_NONE;
			switch (gState.colorMaterialMode)
			{
				case GL_AMBIENT:				cm = CM_AMBIENT;				break;
				case GL_DIFFUSE:				cm = CM_DIFFUSE;				break;
				case GL_AMBIENT_AND_DIFFUSE:	cm = CM_AMBIENT_AND_DIFFUSE;	break;
				case GL_EMISSION:				cm = CM_EMISSION;				break;
				default:						cm = CM_NONE;					break;
			}
			key |= cm << KEY_CM_SHIFT;
		}
	}

	if (needNormal && (gState.normalize || gState.rescaleNormal))
		key |= KEY_NORMALIZE;

	if (gState.fog)
	{
		uint32_t mode = 0;
		if (gState.fogMode == GL_EXP)		mode = 1;
		else if (gState.fogMode == GL_EXP2)	mode = 2;
		key |= KEY_FOG | (mode << KEY_FOGMODE_SHIFT);
	}

	if (gState.alphaTest && gState.alphaFunc != GL_ALWAYS)
		key |= KEY_ALPHATEST;

	return key;
}

static int AlphaFuncIndex(GLenum func)
{
	switch (func)
	{
		case GL_NEVER:		return 0;
		case GL_LESS:		return 1;
		case GL_EQUAL:		return 2;
		case GL_LEQUAL:		return 3;
		case GL_GREATER:	return 4;
		case GL_NOTEQUAL:	return 5;
		case GL_GEQUAL:		return 6;
		default:			return 7;
	}
}

static void UpdateDerivedMatrices(void)
{
	if (gDerivedSerial == gSerialMatrices)
		return;
	FFP_Mat4_Multiply(gProjectionStack[gProjectionDepth], TopModelview(), gMVP);
	FFP_Mat4_NormalMatrix(TopModelview(), gNormalMatrix);
	gDerivedSerial = gSerialMatrices;
}

// Selects the program for the current state and uploads stale uniforms.
static bool PrepareProgram(void)
{
	uint32_t key = ComputeProgramKey();

	Program* p = gCurrentProgram;
	if (!p || p->key != key)
	{
		p = FindOrCreateProgram(key);
		if (!p)
			return false;
	}

	if (gCurrentProgram != p)
	{
		glUseProgram(p->program);
		gCurrentProgram = p;
		gStats.programSwitches++;
	}

	if (p->sMatrices != gSerialMatrices)
	{
		UpdateDerivedMatrices();
		glUniformMatrix4fv(p->uMVP, 1, GL_FALSE, gMVP);
		glUniformMatrix4fv(p->uMV, 1, GL_FALSE, TopModelview());
		if (p->uNormalMatrix >= 0)
			glUniformMatrix3fv(p->uNormalMatrix, 1, GL_FALSE, gNormalMatrix);
		p->sMatrices = gSerialMatrices;
	}

	if (p->sTexMatrices != gSerialTexMatrices)
	{
		for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
		{
			if (p->uTexMatrix[u] >= 0)
				glUniformMatrix4fv(p->uTexMatrix[u], 1, GL_FALSE, gTextureStack[u][gTextureDepth[u]]);
		}
		p->sTexMatrices = gSerialTexMatrices;
	}

	if ((key & KEY_LIGHTING) && p->sLights != gSerialLights)
	{
		float pos[FFP_MAX_SHADER_LIGHTS][4];
		float amb[FFP_MAX_SHADER_LIGHTS][4];
		float dif[FFP_MAX_SHADER_LIGHTS][4];
		int n = 0;

		for (int i = 0; i < FFP_MAX_LIGHTS && n < FFP_MAX_SHADER_LIGHTS; i++)
		{
			const Light* l = &gState.lights[i];
			if (!l->enabled)
				continue;
			memcpy(pos[n], l->position, sizeof(float) * 4);
			memcpy(amb[n], l->ambient, sizeof(float) * 4);
			memcpy(dif[n], l->diffuse, sizeof(float) * 4);
			n++;
		}

		glUniform1i(p->uNumLights, n);
		if (n > 0)
		{
			glUniform4fv(p->uLightPosition, n, &pos[0][0]);
			glUniform4fv(p->uLightAmbient, n, &amb[0][0]);
			glUniform4fv(p->uLightDiffuse, n, &dif[0][0]);
		}
		glUniform4fv(p->uSceneAmbient, 1, gState.lightModelAmbient);
		if (p->uMatAmbient >= 0)	glUniform4fv(p->uMatAmbient, 1, gState.matAmbient);
		if (p->uMatDiffuse >= 0)	glUniform4fv(p->uMatDiffuse, 1, gState.matDiffuse);
		if (p->uMatEmission >= 0)	glUniform4fv(p->uMatEmission, 1, gState.matEmission);
		p->sLights = gSerialLights;
	}

	if ((key & KEY_FOG) && p->sFog != gSerialFog)
	{
		float range = gState.fogEnd - gState.fogStart;
		float params[4] =
		{
			gState.fogStart,
			gState.fogEnd,
			gState.fogDensity,
			(range != 0.0f) ? (1.0f / range) : 0.0f
		};
		glUniform4fv(p->uFogParams, 1, params);
		glUniform4fv(p->uFogColor, 1, gState.fogColor);
		p->sFog = gSerialFog;
	}

	if ((key & KEY_ALPHATEST) && p->sAlpha != gSerialAlpha)
	{
		float ref = gState.alphaRef;
		if (ref < 0.0f) ref = 0.0f;
		if (ref > 1.0f) ref = 1.0f;
		glUniform1f(p->uAlphaRef, ref);
		glUniform1i(p->uAlphaFunc, AlphaFuncIndex(gState.alphaFunc));
		p->sAlpha = gSerialAlpha;
	}

	return true;
}

/****************************/
/*    PRIMITIVE HELPERS     */
/****************************/

// Maps a legacy primitive onto one ES/Core supports natively.
// Quads need an index expansion and are reported as GL_TRIANGLES.
static GLenum NativeMode(GLenum mode, bool* outNeedsQuadExpansion)
{
	*outNeedsQuadExpansion = false;
	switch (mode)
	{
		case GL_QUADS:
			*outNeedsQuadExpansion = true;
			return GL_TRIANGLES;

		case GL_QUAD_STRIP:
			return GL_TRIANGLE_STRIP;

		case GL_POLYGON:
			return GL_TRIANGLE_FAN;

		default:
			return mode;
	}
}

static size_t ElementSize(GLint size, GLenum type)
{
	switch (type)
	{
		case GL_UNSIGNED_BYTE:
		case GL_BYTE:
			return (size_t) size;
		case GL_UNSIGNED_SHORT:
		case GL_SHORT:
			return (size_t) size * 2;
		case GL_FLOAT:
		case GL_INT:
		case GL_UNSIGNED_INT:
		default:
			return (size_t) size * 4;
	}
}

static uint32_t ReadIndex(const void* indices, GLenum type, size_t i)
{
	switch (type)
	{
		case GL_UNSIGNED_BYTE:	return ((const uint8_t*) indices)[i];
		case GL_UNSIGNED_SHORT:	return ((const uint16_t*) indices)[i];
		default:				return ((const uint32_t*) indices)[i];
	}
}

/****************************/
/*    CLIENT ARRAYS         */
/****************************/

typedef struct
{
	const ClientArray*	array;
	int					loc;
	bool				normalized;
} ArrayBinding;

static int CollectArrayBindings(ArrayBinding out[NUM_ATTRS], uint32_t key)
{
	int n = 0;

	if (gVertexArray.enabled && gVertexArray.pointer)
		out[n++] = (ArrayBinding) { &gVertexArray, ATTR_POSITION, false };

	bool wantNormals = (key & (KEY_LIGHTING | KEY_TEXGEN0 | KEY_TEXGEN1)) != 0;
	if (wantNormals && gNormalArray.enabled && gNormalArray.pointer)
		out[n++] = (ArrayBinding) { &gNormalArray, ATTR_NORMAL, gNormalArray.type != GL_FLOAT };

	if (gColorArray.enabled && gColorArray.pointer)
		out[n++] = (ArrayBinding) { &gColorArray, ATTR_COLOR, gColorArray.type != GL_FLOAT };

	if ((key & KEY_TEX0) && !(key & KEY_TEXGEN0) && gTexCoordArray[0].enabled && gTexCoordArray[0].pointer)
		out[n++] = (ArrayBinding) { &gTexCoordArray[0], ATTR_TEXCOORD0, false };

	if ((key & KEY_TEX1) && !(key & KEY_TEXGEN1) && gTexCoordArray[1].enabled && gTexCoordArray[1].pointer)
		out[n++] = (ArrayBinding) { &gTexCoordArray[1], ATTR_TEXCOORD1, false };

	return n;
}

// Sets the generic (constant) values for attributes not sourced from arrays.
static void ApplyConstantAttribs(uint32_t arrayMask)
{
	if (!(arrayMask & (1u << ATTR_NORMAL)))
		SetAttribConstant(ATTR_NORMAL, gState.normal[0], gState.normal[1], gState.normal[2], 0.0f);

	if (!(arrayMask & (1u << ATTR_COLOR)))
		SetAttribConstant(ATTR_COLOR, gState.color[0], gState.color[1], gState.color[2], gState.color[3]);

	for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
	{
		int loc = ATTR_TEXCOORD0 + u;
		if (!(arrayMask & (1u << loc)))
		{
			const float* tc = gState.tex[u].currentTexCoord;
			SetAttribConstant(loc, tc[0], tc[1], tc[2], tc[3]);
		}
	}
}

/****************************/
/*    STATIC CACHE TABLE    */
/****************************/

static size_t HashPointer(const void* p, size_t capacity)
{
	uintptr_t x = (uintptr_t) p;
	x ^= x >> 17;
	x *= (uintptr_t) 0xed5ad4bbu;
	x ^= x >> 11;
	return (size_t) x & (capacity - 1);
}

static StaticEntry* StaticFind(const void* owner)
{
	if (!gStaticCapacity)
		return NULL;
	size_t i = HashPointer(owner, gStaticCapacity);
	while (gStaticTable[i].owner)
	{
		if (gStaticTable[i].owner == owner)
			return &gStaticTable[i];
		i = (i + 1) & (gStaticCapacity - 1);
	}
	return NULL;
}

static StaticEntry* StaticInsert(const void* owner)
{
	if ((gStaticCount + 1) * 2 > gStaticCapacity)
	{
		size_t newCap = gStaticCapacity ? gStaticCapacity * 2 : 256;
		StaticEntry* newTable = (StaticEntry*) calloc(newCap, sizeof(StaticEntry));
		if (!newTable)
			return NULL;
		for (size_t j = 0; j < gStaticCapacity; j++)
		{
			if (!gStaticTable[j].owner)
				continue;
			size_t k = HashPointer(gStaticTable[j].owner, newCap);
			while (newTable[k].owner)
				k = (k + 1) & (newCap - 1);
			newTable[k] = gStaticTable[j];
		}
		free(gStaticTable);
		gStaticTable = newTable;
		gStaticCapacity = newCap;
	}

	size_t i = HashPointer(owner, gStaticCapacity);
	while (gStaticTable[i].owner)
		i = (i + 1) & (gStaticCapacity - 1);

	memset(&gStaticTable[i], 0, sizeof(StaticEntry));
	gStaticTable[i].owner = owner;
	gStaticCount++;
	return &gStaticTable[i];
}

static void StaticRemoveAt(size_t i)
{
	StaticEntry* e = &gStaticTable[i];
	if (e->vbo)
	{
		if (gBoundArrayBuffer == e->vbo)
			gBoundArrayBuffer = 0;
		glDeleteBuffers(1, &e->vbo);
	}
	if (e->ebo)
	{
		if (gBoundElementBuffer == e->ebo)
			gBoundElementBuffer = 0;
		glDeleteBuffers(1, &e->ebo);
	}
	memset(e, 0, sizeof(*e));
	gStaticCount--;

		/* BACKWARD-SHIFT DELETION */

	size_t mask = gStaticCapacity - 1;
	size_t hole = i;
	size_t j = (i + 1) & mask;
	while (gStaticTable[j].owner)
	{
		size_t home = HashPointer(gStaticTable[j].owner, gStaticCapacity);
		bool move = (hole <= j) ? (home <= hole || home > j) : (home <= hole && home > j);
		if (move)
		{
			gStaticTable[hole] = gStaticTable[j];
			memset(&gStaticTable[j], 0, sizeof(StaticEntry));
			hole = j;
		}
		j = (j + 1) & mask;
	}
}

void FFP_SetStaticArrayKey(const void* owner, uint32_t version)
{
	gPendingStaticOwner = owner;
	gPendingStaticVersion = version;
}

void FFP_ReleaseStaticArrays(const void* owner)
{
	if (!owner || !gStaticCapacity)
		return;
	size_t i = HashPointer(owner, gStaticCapacity);
	while (gStaticTable[i].owner)
	{
		if (gStaticTable[i].owner == owner)
		{
			StaticRemoveAt(i);
			return;
		}
		i = (i + 1) & (gStaticCapacity - 1);
	}
}

void FFP_ReleaseAllStaticArrays(void)
{
	for (size_t i = 0; i < gStaticCapacity; i++)
	{
		StaticEntry* e = &gStaticTable[i];
		if (!e->owner)
			continue;
		if (e->vbo) glDeleteBuffers(1, &e->vbo);
		if (e->ebo) glDeleteBuffers(1, &e->ebo);
		memset(e, 0, sizeof(*e));
	}
	gStaticCount = 0;
	gBoundArrayBuffer = 0;
	gBoundElementBuffer = 0;
	gPendingStaticOwner = NULL;
}

/****************************/
/*    DRAW SUBMISSION       */
/****************************/

// Builds a (rebased) GPU index list for an indexed or sequential draw,
// expanding quads into triangle pairs if needed.
// Returns a pointer into scratch memory; *outType is GL_UNSIGNED_SHORT or GL_UNSIGNED_INT.
static void* BuildIndices(const void* indices, GLenum indexType, GLsizei count, uint32_t base,
						bool expandQuads, uint32_t span, GLenum* outType, GLsizei* outCount, size_t* outBytes)
{
	GLsizei outN = expandQuads ? (count / 4) * 6 : count;
	bool shortIdx = span < 65535u;
	size_t idxSize = shortIdx ? 2 : 4;
	size_t bytes = (size_t) outN * idxSize;

	if (bytes > gIndexScratchCapacity)
	{
		size_t newCap = gIndexScratchCapacity ? gIndexScratchCapacity : 16384;
		while (newCap < bytes)
			newCap *= 2;
		uint8_t* p = (uint8_t*) realloc(gIndexScratch, newCap);
		if (!p)
			return NULL;
		gIndexScratch = p;
		gIndexScratchCapacity = newCap;
	}
	uint8_t* idxBuf = gIndexScratch;

	GLsizei o = 0;
	if (expandQuads)
	{
		static const int kQuadPattern[6] = {0, 1, 2, 0, 2, 3};
		for (GLsizei q = 0; q + 3 < count; q += 4)
		{
			for (int k = 0; k < 6; k++)
			{
				uint32_t v = indices ? ReadIndex(indices, indexType, (size_t)(q + kQuadPattern[k])) : (uint32_t)(q + kQuadPattern[k]);
				v -= base;
				if (shortIdx)	((uint16_t*) idxBuf)[o++] = (uint16_t) v;
				else			((uint32_t*) idxBuf)[o++] = v;
			}
		}
	}
	else
	{
		for (GLsizei i = 0; i < count; i++)
		{
			uint32_t v = indices ? ReadIndex(indices, indexType, (size_t) i) : (uint32_t) i;
			v -= base;
			if (shortIdx)	((uint16_t*) idxBuf)[o++] = (uint16_t) v;
			else			((uint32_t*) idxBuf)[o++] = v;
		}
	}

	*outType = shortIdx ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
	*outCount = o;
	*outBytes = (size_t) o * idxSize;
	return idxBuf;
}

static size_t ArrayUploadBytes(const ClientArray* a, uint32_t numVerts)
{
	size_t elem = ElementSize(a->size, a->type);
	size_t stride = a->stride ? (size_t) a->stride : elem;
	return (numVerts > 0) ? ((size_t)(numVerts - 1) * stride + elem) : 0;
}

static void UploadArraysToStream(const ArrayBinding* bindings, int numBindings, uint32_t first, uint32_t numVerts, uint32_t* outMask)
{
	// Room for every attribute of this draw, including alignment padding
	size_t total = 0;
	for (int b = 0; b < numBindings; b++)
		total += ArrayUploadBytes(bindings[b].array, numVerts) + 15u;
	StreamReserve(GL_ARRAY_BUFFER, total);

	uint32_t mask = 0;
	for (int b = 0; b < numBindings; b++)
	{
		const ClientArray* a = bindings[b].array;
		size_t elem = ElementSize(a->size, a->type);
		size_t stride = a->stride ? (size_t) a->stride : elem;
		const uint8_t* src = (const uint8_t*) a->pointer + (size_t) first * stride;
		size_t bytes = ArrayUploadBytes(a, numVerts);

		size_t offset = StreamUpload(GL_ARRAY_BUFFER, src, bytes);
		SetAttribEnabled(bindings[b].loc, true);
		glVertexAttribPointer(bindings[b].loc, a->size, a->type, bindings[b].normalized ? GL_TRUE : GL_FALSE,
							(GLsizei) stride, (const void*)(uintptr_t) offset);
		mask |= 1u << bindings[b].loc;
	}
	*outMask = mask;
}

static bool StaticEntryMatches(const StaticEntry* e, const ArrayBinding* bindings, int numBindings,
							   GLenum mode, GLsizei count, GLenum type, const void* indices)
{
	if (e->version != gPendingStaticVersion || e->indices != indices || e->indexCount != count
		|| e->indexType != type || e->mode != mode || !e->vbo || !e->ebo)
		return false;

	for (int b = 0; b < numBindings; b++)
	{
		const ClientArray* a = bindings[b].array;
		int loc = bindings[b].loc;
		if (!(e->arrayMask & (1u << loc)))
			return false;
		if (e->pointers[loc] != a->pointer || e->sizes[loc] != a->size || e->types[loc] != a->type || e->strides[loc] != a->stride)
			return false;
	}
	return true;
}

static bool DrawStaticCached(const ArrayBinding* bindings, int numBindings, GLenum mode, GLsizei count,
							 GLenum type, const void* indices)
{
	const void* owner = gPendingStaticOwner;
	StaticEntry* e = StaticFind(owner);

	if (!e || !StaticEntryMatches(e, bindings, numBindings, mode, count, type, indices))
	{
		if (!e)
		{
			e = StaticInsert(owner);
			if (!e)
				return false;
		}

			/* SCAN INDEX RANGE */

		uint32_t minV = 0xFFFFFFFFu, maxV = 0;
		for (GLsizei i = 0; i < count; i++)
		{
			uint32_t v = ReadIndex(indices, type, (size_t) i);
			if (v < minV) minV = v;
			if (v > maxV) maxV = v;
		}
		uint32_t numVerts = maxV - minV + 1;

			/* LAY OUT VERTEX DATA */

		size_t total = 0;
		size_t offsets[NUM_ATTRS] = {0};
		for (int b = 0; b < numBindings; b++)
		{
			const ClientArray* a = bindings[b].array;
			size_t elem = ElementSize(a->size, a->type);
			total = (total + 15u) & ~(size_t)15u;
			offsets[bindings[b].loc] = total;
			total += (size_t) numVerts * elem;
		}

		uint8_t* staging = (uint8_t*) Scratch(total ? total : 16);
		if (!staging)
			return false;

		memset(e->pointers, 0, sizeof(e->pointers));
		e->arrayMask = 0;
		for (int b = 0; b < numBindings; b++)
		{
			const ClientArray* a = bindings[b].array;
			int loc = bindings[b].loc;
			size_t elem = ElementSize(a->size, a->type);
			size_t stride = a->stride ? (size_t) a->stride : elem;
			const uint8_t* src = (const uint8_t*) a->pointer + (size_t) minV * stride;
			uint8_t* dst = staging + offsets[loc];
			if (stride == elem)
				memcpy(dst, src, (size_t) numVerts * elem);
			else
				for (uint32_t v = 0; v < numVerts; v++)
					memcpy(dst + v * elem, src + v * stride, elem);

			e->pointers[loc] = a->pointer;
			e->sizes[loc] = a->size;
			e->types[loc] = a->type;
			e->strides[loc] = a->stride;
			e->offsets[loc] = offsets[loc];
			e->arrayMask |= 1u << loc;
		}

		if (!e->vbo) glGenBuffers(1, &e->vbo);
		if (!e->ebo) glGenBuffers(1, &e->ebo);

		BindArrayBuffer(e->vbo);
		glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) total, staging, GL_STATIC_DRAW);

		bool expandQuads;
		GLenum nativeMode = NativeMode(mode, &expandQuads);
		GLenum gpuType;
		GLsizei gpuCount;
		size_t idxBytes;
		void* idx = BuildIndices(indices, type, count, minV, expandQuads, numVerts, &gpuType, &gpuCount, &idxBytes);
		if (!idx)
			return false;

		BindElementBuffer(e->ebo);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr) idxBytes, idx, GL_STATIC_DRAW);

		e->version = gPendingStaticVersion;
		e->indices = indices;
		e->indexCount = count;
		e->indexType = type;
		e->mode = mode;
		e->gpuIndexType = gpuType;
		e->gpuIndexCount = gpuCount;
		e->gpuMode = nativeMode;
	}

			/* BIND CACHED BUFFERS */

	BindArrayBuffer(e->vbo);
	BindElementBuffer(e->ebo);

	uint32_t mask = 0;
	for (int b = 0; b < numBindings; b++)
	{
		const ClientArray* a = bindings[b].array;
		int loc = bindings[b].loc;
		SetAttribEnabled(loc, true);
		glVertexAttribPointer(loc, a->size, a->type, bindings[b].normalized ? GL_TRUE : GL_FALSE,
							0, (const void*)(uintptr_t) e->offsets[loc]);
		mask |= 1u << loc;
	}
	ApplyConstantAttribs(mask);

	glDrawElements(e->gpuMode, e->gpuIndexCount, e->gpuIndexType, (const void*) 0);

	gStats.drawCalls++;
	gStats.cachedDraws++;
	return true;
}

static void DrawClientArrays(GLenum mode, GLint first, GLsizei count, GLenum indexType, const void* indices)
{
	const void* staticOwner = gPendingStaticOwner;
	gPendingStaticOwner = NULL;

	if (count <= 0 || !gFFPInitialized)
		return;

	if (!gVertexArray.enabled || !gVertexArray.pointer)
		return;

	if (!PrepareProgram())
		return;

	uint32_t key = gCurrentProgram->key;
	ArrayBinding bindings[NUM_ATTRS];
	int numBindings = CollectArrayBindings(bindings, key);

	glBindVertexArray(gVAO);

			/* CACHED STATIC GEOMETRY */

	if (staticOwner && indices)
	{
		gPendingStaticOwner = staticOwner;
		bool ok = DrawStaticCached(bindings, numBindings, mode, count, indexType, indices);
		gPendingStaticOwner = NULL;
		if (ok)
			return;
	}

			/* DETERMINE VERTEX RANGE */

	uint32_t minV, maxV;
	if (indices)
	{
		minV = 0xFFFFFFFFu;
		maxV = 0;
		for (GLsizei i = 0; i < count; i++)
		{
			uint32_t v = ReadIndex(indices, indexType, (size_t) i);
			if (v < minV) minV = v;
			if (v > maxV) maxV = v;
		}
	}
	else
	{
		minV = (uint32_t) first;
		maxV = (uint32_t)(first + count - 1);
	}
	uint32_t numVerts = maxV - minV + 1;

			/* STREAM VERTEX DATA */

	uint32_t mask = 0;
	UploadArraysToStream(bindings, numBindings, minV, numVerts, &mask);
	ApplyConstantAttribs(mask);

			/* DRAW */

	bool expandQuads;
	GLenum nativeMode = NativeMode(mode, &expandQuads);

	if (!indices && !expandQuads)
	{
		glDrawArrays(nativeMode, 0, count);
	}
	else
	{
		GLenum gpuType;
		GLsizei gpuCount;
		size_t idxBytes;
		// The uploaded vertices start at minV. Indices from the caller are rebased onto
		// that; generated ones (non-indexed quads) already count from 0.
		uint32_t indexBase = indices ? minV : 0;
		void* idx = BuildIndices(indices, indexType, count, indexBase, expandQuads, numVerts, &gpuType, &gpuCount, &idxBytes);
		if (!idx || gpuCount == 0)
			return;
		size_t offset = StreamUpload(GL_ELEMENT_ARRAY_BUFFER, idx, idxBytes);
		glDrawElements(nativeMode, gpuCount, gpuType, (const void*)(uintptr_t) offset);
	}

	gStats.drawCalls++;
}

void FFP_DrawArrays(GLenum mode, GLint first, GLsizei count)
{
	DrawClientArrays(mode, first, count, 0, NULL);
}

void FFP_DrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices)
{
	if (!indices)
		return;
	DrawClientArrays(mode, 0, count, type, indices);
}

/****************************/
/*    IMMEDIATE MODE        */
/****************************/

void FFP_Begin(GLenum mode)
{
	gInBeginEnd = true;
	gImmMode = mode;
	gImmCount = 0;
}

static void ImmEmit(float x, float y, float z)
{
	if (!gInBeginEnd)
		return;

	if (gImmCount >= gImmCapacity)
	{
		size_t newCap = gImmCapacity ? gImmCapacity * 2 : 1024;
		ImmVertex* p = (ImmVertex*) realloc(gImmVerts, newCap * sizeof(ImmVertex));
		if (!p)
			return;
		gImmVerts = p;
		gImmCapacity = newCap;
	}

	ImmVertex* v = &gImmVerts[gImmCount++];
	v->x = x;
	v->y = y;
	v->z = z;
	v->nx = gState.normal[0];
	v->ny = gState.normal[1];
	v->nz = gState.normal[2];
	v->r = gState.color[0];
	v->g = gState.color[1];
	v->b = gState.color[2];
	v->a = gState.color[3];
	v->s0 = gState.tex[0].currentTexCoord[0];
	v->t0 = gState.tex[0].currentTexCoord[1];
	v->s1 = gState.tex[1].currentTexCoord[0];
	v->t1 = gState.tex[1].currentTexCoord[1];
}

void FFP_End(void)
{
	if (!gInBeginEnd)
		return;
	gInBeginEnd = false;

	if (gImmCount == 0 || !gFFPInitialized)
		return;

	bool expandQuads;
	GLenum nativeMode = NativeMode(gImmMode, &expandQuads);

	const ImmVertex* verts = gImmVerts;
	size_t count = gImmCount;

	if (expandQuads)
	{
		size_t numQuads = count / 4;
		size_t outCount = numQuads * 6;
		if (outCount == 0)
			return;
		if (outCount > gImmExpandedCapacity)
		{
			size_t newCap = gImmExpandedCapacity ? gImmExpandedCapacity : 1024;
			while (newCap < outCount)
				newCap *= 2;
			ImmVertex* p = (ImmVertex*) realloc(gImmExpanded, newCap * sizeof(ImmVertex));
			if (!p)
				return;
			gImmExpanded = p;
			gImmExpandedCapacity = newCap;
		}
		size_t o = 0;
		for (size_t q = 0; q < numQuads; q++)
		{
			const ImmVertex* src = &gImmVerts[q * 4];
			gImmExpanded[o++] = src[0];
			gImmExpanded[o++] = src[1];
			gImmExpanded[o++] = src[2];
			gImmExpanded[o++] = src[0];
			gImmExpanded[o++] = src[2];
			gImmExpanded[o++] = src[3];
		}
		verts = gImmExpanded;
		count = outCount;
	}

	if (!PrepareProgram())
		return;

	uint32_t key = gCurrentProgram->key;

	glBindVertexArray(gVAO);

	size_t offset = StreamUpload(GL_ARRAY_BUFFER, verts, count * sizeof(ImmVertex));
	const GLsizei stride = (GLsizei) sizeof(ImmVertex);

	SetAttribEnabled(ATTR_POSITION, true);
	glVertexAttribPointer(ATTR_POSITION, 3, GL_FLOAT, GL_FALSE, stride, (const void*)(uintptr_t)(offset + offsetof(ImmVertex, x)));

	SetAttribEnabled(ATTR_COLOR, true);
	glVertexAttribPointer(ATTR_COLOR, 4, GL_FLOAT, GL_FALSE, stride, (const void*)(uintptr_t)(offset + offsetof(ImmVertex, r)));

	uint32_t mask = (1u << ATTR_POSITION) | (1u << ATTR_COLOR);

	if (key & (KEY_LIGHTING | KEY_TEXGEN0 | KEY_TEXGEN1))
	{
		SetAttribEnabled(ATTR_NORMAL, true);
		glVertexAttribPointer(ATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, stride, (const void*)(uintptr_t)(offset + offsetof(ImmVertex, nx)));
		mask |= 1u << ATTR_NORMAL;
	}

	if (key & KEY_TEX0)
	{
		SetAttribEnabled(ATTR_TEXCOORD0, true);
		glVertexAttribPointer(ATTR_TEXCOORD0, 2, GL_FLOAT, GL_FALSE, stride, (const void*)(uintptr_t)(offset + offsetof(ImmVertex, s0)));
		mask |= 1u << ATTR_TEXCOORD0;
	}

	if (key & KEY_TEX1)
	{
		SetAttribEnabled(ATTR_TEXCOORD1, true);
		glVertexAttribPointer(ATTR_TEXCOORD1, 2, GL_FLOAT, GL_FALSE, stride, (const void*)(uintptr_t)(offset + offsetof(ImmVertex, s1)));
		mask |= 1u << ATTR_TEXCOORD1;
	}

	ApplyConstantAttribs(mask);

	glDrawArrays(nativeMode, 0, (GLsizei) count);
	gStats.drawCalls++;
}

void FFP_Vertex2f(GLfloat x, GLfloat y)			{ ImmEmit(x, y, 0.0f); }
void FFP_Vertex2fv(const GLfloat* v)			{ ImmEmit(v[0], v[1], 0.0f); }
void FFP_Vertex3f(GLfloat x, GLfloat y, GLfloat z)	{ ImmEmit(x, y, z); }
void FFP_Vertex3fv(const GLfloat* v)			{ ImmEmit(v[0], v[1], v[2]); }

void FFP_TexCoord2f(GLfloat s, GLfloat t)
{
	float* tc = gState.tex[0].currentTexCoord;
	tc[0] = s; tc[1] = t; tc[2] = 0.0f; tc[3] = 1.0f;
}

void FFP_TexCoord2fv(const GLfloat* v)
{
	FFP_TexCoord2f(v[0], v[1]);
}

void FFP_MultiTexCoord2f(GLenum unit, GLfloat s, GLfloat t)
{
	int u = (int)(unit - GL_TEXTURE0);
	if (u < 0 || u >= FFP_MAX_TEXTURE_UNITS)
		return;
	float* tc = gState.tex[u].currentTexCoord;
	tc[0] = s; tc[1] = t; tc[2] = 0.0f; tc[3] = 1.0f;
}

void FFP_Color4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
	gState.color[0] = r;
	gState.color[1] = g;
	gState.color[2] = b;
	gState.color[3] = a;
}

void FFP_Color3f(GLfloat r, GLfloat g, GLfloat b)	{ FFP_Color4f(r, g, b, 1.0f); }
void FFP_Color4fv(const GLfloat* v)					{ FFP_Color4f(v[0], v[1], v[2], v[3]); }

void FFP_Color4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a)
{
	FFP_Color4f(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
}

void FFP_Normal3f(GLfloat x, GLfloat y, GLfloat z)
{
	gState.normal[0] = x;
	gState.normal[1] = y;
	gState.normal[2] = z;
}

void FFP_Normal3fv(const GLfloat* v)
{
	FFP_Normal3f(v[0], v[1], v[2]);
}

/****************************/
/*    MATRICES              */
/****************************/

void FFP_MatrixMode(GLenum mode)
{
	if (mode == GL_MODELVIEW || mode == GL_PROJECTION || mode == GL_TEXTURE)
		gState.matrixMode = mode;
}

void FFP_LoadIdentity(void)
{
	FFP_Mat4_Identity(CurrentMatrix());
	CurrentMatrixChanged();
}

void FFP_PushMatrix(void)
{
	switch (gState.matrixMode)
	{
		case GL_PROJECTION:
			if (gProjectionDepth + 1 >= PROJECTION_STACK_DEPTH)
			{
				SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "FFP: projection stack overflow");
				return;
			}
			memcpy(gProjectionStack[gProjectionDepth + 1], gProjectionStack[gProjectionDepth], sizeof(float) * 16);
			gProjectionDepth++;
			break;

		case GL_TEXTURE:
		{
			int u = gState.activeUnit;
			if (gTextureDepth[u] + 1 >= TEXTURE_STACK_DEPTH)
			{
				SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "FFP: texture stack overflow");
				return;
			}
			memcpy(gTextureStack[u][gTextureDepth[u] + 1], gTextureStack[u][gTextureDepth[u]], sizeof(float) * 16);
			gTextureDepth[u]++;
			break;
		}

		default:
			if (gModelviewDepth + 1 >= MODELVIEW_STACK_DEPTH)
			{
				SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "FFP: modelview stack overflow");
				return;
			}
			memcpy(gModelviewStack[gModelviewDepth + 1], gModelviewStack[gModelviewDepth], sizeof(float) * 16);
			gModelviewDepth++;
			break;
	}
}

void FFP_PopMatrix(void)
{
	switch (gState.matrixMode)
	{
		case GL_PROJECTION:
			if (gProjectionDepth > 0)
				gProjectionDepth--;
			break;

		case GL_TEXTURE:
			if (gTextureDepth[gState.activeUnit] > 0)
				gTextureDepth[gState.activeUnit]--;
			break;

		default:
			if (gModelviewDepth > 0)
				gModelviewDepth--;
			break;
	}
	CurrentMatrixChanged();
}

void FFP_LoadMatrixf(const GLfloat* m)
{
	memcpy(CurrentMatrix(), m, sizeof(float) * 16);
	CurrentMatrixChanged();
}

void FFP_MultMatrixf(const GLfloat* m)
{
	float* cur = CurrentMatrix();
	FFP_Mat4_Multiply(cur, m, cur);
	CurrentMatrixChanged();
}

void FFP_Translatef(GLfloat x, GLfloat y, GLfloat z)
{
	float* m = CurrentMatrix();
	m[12] += m[0] * x + m[4] * y + m[8]  * z;
	m[13] += m[1] * x + m[5] * y + m[9]  * z;
	m[14] += m[2] * x + m[6] * y + m[10] * z;
	m[15] += m[3] * x + m[7] * y + m[11] * z;
	CurrentMatrixChanged();
}

void FFP_Scalef(GLfloat x, GLfloat y, GLfloat z)
{
	float* m = CurrentMatrix();
	for (int i = 0; i < 4; i++)
	{
		m[0 + i] *= x;
		m[4 + i] *= y;
		m[8 + i] *= z;
	}
	CurrentMatrixChanged();
}

void FFP_Rotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z)
{
	float r[16];
	FFP_Mat4_Rotate(r, angle, x, y, z);
	FFP_MultMatrixf(r);
}

void FFP_Ortho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar)
{
	float o[16];
	FFP_Mat4_Ortho(o, (float) left, (float) right, (float) bottom, (float) top, (float) zNear, (float) zFar);
	FFP_MultMatrixf(o);
}

void FFP_Frustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar)
{
	float f[16];
	FFP_Mat4_Frustum(f, (float) left, (float) right, (float) bottom, (float) top, (float) zNear, (float) zFar);
	FFP_MultMatrixf(f);
}

/****************************/
/*    ENABLE / DISABLE      */
/****************************/

// Capabilities forwarded to the driver. Everything else is either emulated
// or silently tracked (so the game never trips a GL_INVALID_ENUM).
static bool IsNativeCap(GLenum cap)
{
	switch (cap)
	{
		case GL_BLEND:
		case GL_CULL_FACE:
		case GL_DEPTH_TEST:
		case GL_DITHER:
		case GL_POLYGON_OFFSET_FILL:
		case GL_SCISSOR_TEST:
		case GL_STENCIL_TEST:
		case GL_SAMPLE_ALPHA_TO_COVERAGE:
		case GL_SAMPLE_COVERAGE:
			return true;

#if !N2_GLES3
		case GL_MULTISAMPLE:
		case GL_LINE_SMOOTH:
		case GL_POLYGON_OFFSET_LINE:
			return true;
#endif

		default:
			return false;
	}
}

static bool* UnknownCapSlot(GLenum cap, bool create)
{
	for (int i = 0; i < gNumUnknownCaps; i++)
	{
		if (gUnknownCaps[i] == cap)
			return &gUnknownCapsState[i];
	}
	if (!create || gNumUnknownCaps >= (int) SDL_arraysize(gUnknownCaps))
		return NULL;
	gUnknownCaps[gNumUnknownCaps] = cap;
	gUnknownCapsState[gNumUnknownCaps] = false;
	return &gUnknownCapsState[gNumUnknownCaps++];
}

static void SetCap(GLenum cap, bool on)
{
	if (cap >= GL_LIGHT0 && cap < GL_LIGHT0 + FFP_MAX_LIGHTS)
	{
		Light* l = &gState.lights[cap - GL_LIGHT0];
		if (l->enabled != on)
		{
			l->enabled = on;
			gSerialLights++;
		}
		return;
	}

	TexUnit* tu = &gState.tex[gState.activeUnit];

	switch (cap)
	{
		case GL_LIGHTING:			gState.lighting = on;		break;
		case GL_COLOR_MATERIAL:		gState.colorMaterial = on;	break;
		case GL_NORMALIZE:			gState.normalize = on;		break;
		case GL_RESCALE_NORMAL:		gState.rescaleNormal = on;	break;
		case GL_FOG:				gState.fog = on;			break;
		case GL_ALPHA_TEST:			gState.alphaTest = on;		break;
		case GL_TEXTURE_2D:			tu->enabled2D = on;			break;
		case GL_TEXTURE_GEN_S:		tu->genS = on;				break;
		case GL_TEXTURE_GEN_T:		tu->genT = on;				break;

		default:
			if (IsNativeCap(cap))
			{
				if (on)
					glEnable(cap);
				else
					glDisable(cap);
			}
			else
			{
				bool* slot = UnknownCapSlot(cap, true);
				if (slot)
					*slot = on;
			}
			break;
	}
}

void FFP_Enable(GLenum cap)		{ SetCap(cap, true); }
void FFP_Disable(GLenum cap)	{ SetCap(cap, false); }

GLboolean FFP_IsEnabled(GLenum cap)
{
	if (cap >= GL_LIGHT0 && cap < GL_LIGHT0 + FFP_MAX_LIGHTS)
		return gState.lights[cap - GL_LIGHT0].enabled;

	const TexUnit* tu = &gState.tex[gState.activeUnit];

	switch (cap)
	{
		case GL_LIGHTING:			return gState.lighting;
		case GL_COLOR_MATERIAL:		return gState.colorMaterial;
		case GL_NORMALIZE:			return gState.normalize;
		case GL_RESCALE_NORMAL:		return gState.rescaleNormal;
		case GL_FOG:				return gState.fog;
		case GL_ALPHA_TEST:			return gState.alphaTest;
		case GL_TEXTURE_2D:			return tu->enabled2D;
		case GL_TEXTURE_GEN_S:		return tu->genS;
		case GL_TEXTURE_GEN_T:		return tu->genT;
		case GL_VERTEX_ARRAY:		return gVertexArray.enabled;
		case GL_NORMAL_ARRAY:		return gNormalArray.enabled;
		case GL_COLOR_ARRAY:		return gColorArray.enabled;
		case GL_TEXTURE_COORD_ARRAY:	return gTexCoordArray[gState.clientActiveUnit].enabled;
		default:
			if (IsNativeCap(cap))
				return glIsEnabled(cap);
			else
			{
				bool* slot = UnknownCapSlot(cap, false);
				return slot ? *slot : GL_FALSE;
			}
	}
}

static ClientArray* ClientArrayFor(GLenum array)
{
	switch (array)
	{
		case GL_VERTEX_ARRAY:			return &gVertexArray;
		case GL_NORMAL_ARRAY:			return &gNormalArray;
		case GL_COLOR_ARRAY:			return &gColorArray;
		case GL_TEXTURE_COORD_ARRAY:	return &gTexCoordArray[gState.clientActiveUnit];
		default:						return NULL;
	}
}

void FFP_EnableClientState(GLenum array)
{
	ClientArray* a = ClientArrayFor(array);
	if (a)
		a->enabled = true;
}

void FFP_DisableClientState(GLenum array)
{
	ClientArray* a = ClientArrayFor(array);
	if (a)
		a->enabled = false;
}

void FFP_ActiveTexture(GLenum unit)
{
	int u = (int)(unit - GL_TEXTURE0);
	if (u < 0 || u >= FFP_MAX_TEXTURE_UNITS)
		return;
	if (gState.activeUnit != u)
	{
		gState.activeUnit = u;
		glActiveTexture(unit);
	}
}

void FFP_ClientActiveTexture(GLenum unit)
{
	int u = (int)(unit - GL_TEXTURE0);
	if (u < 0 || u >= FFP_MAX_TEXTURE_UNITS)
		return;
	gState.clientActiveUnit = u;
}

/****************************/
/*    TEXTURE ENVIRONMENT   */
/****************************/

void FFP_TexEnvi(GLenum target, GLenum pname, GLint param)
{
	if (target != GL_TEXTURE_ENV)
		return;

	TexUnit* tu = &gState.tex[gState.activeUnit];
	switch (pname)
	{
		case GL_TEXTURE_ENV_MODE:	tu->envMode = (GLenum) param;		break;
		case GL_COMBINE_RGB:		tu->combineRGB = (GLenum) param;	break;
		case GL_COMBINE_ALPHA:		tu->combineAlpha = (GLenum) param;	break;
		default:					break;		// sources/operands: defaults assumed
	}
}

void FFP_TexEnvf(GLenum target, GLenum pname, GLfloat param)
{
	FFP_TexEnvi(target, pname, (GLint) param);
}

void FFP_TexGeni(GLenum coord, GLenum pname, GLint param)
{
	if (pname != GL_TEXTURE_GEN_MODE)
		return;

	TexUnit* tu = &gState.tex[gState.activeUnit];
	if (coord == GL_S)
		tu->genModeS = (GLenum) param;
	else if (coord == GL_T)
		tu->genModeT = (GLenum) param;
}

/****************************/
/*    ALPHA / FOG           */
/****************************/

void FFP_AlphaFunc(GLenum func, GLfloat ref)
{
	if (gState.alphaFunc != func || gState.alphaRef != ref)
	{
		gState.alphaFunc = func;
		gState.alphaRef = ref;
		gSerialAlpha++;
	}
}

void FFP_Fogf(GLenum pname, GLfloat param)
{
	switch (pname)
	{
		case GL_FOG_MODE:		gState.fogMode = (GLenum) param;	break;
		case GL_FOG_DENSITY:	gState.fogDensity = param;			break;
		case GL_FOG_START:		gState.fogStart = param;			break;
		case GL_FOG_END:		gState.fogEnd = param;				break;
		default:				return;
	}
	gSerialFog++;
}

void FFP_Fogi(GLenum pname, GLint param)
{
	if (pname == GL_FOG_MODE)
	{
		gState.fogMode = (GLenum) param;
		gSerialFog++;
	}
	else
	{
		FFP_Fogf(pname, (GLfloat) param);
	}
}

void FFP_Fogfv(GLenum pname, const GLfloat* params)
{
	if (pname == GL_FOG_COLOR)
	{
		memcpy(gState.fogColor, params, sizeof(float) * 4);
		gSerialFog++;
	}
	else if (pname == GL_FOG_MODE)
	{
		FFP_Fogi(pname, (GLint) params[0]);
	}
	else
	{
		FFP_Fogf(pname, params[0]);
	}
}

/****************************/
/*    LIGHTING              */
/****************************/

void FFP_Lightfv(GLenum light, GLenum pname, const GLfloat* params)
{
	if (light < GL_LIGHT0 || light >= GL_LIGHT0 + FFP_MAX_LIGHTS)
		return;

	Light* l = &gState.lights[light - GL_LIGHT0];

	switch (pname)
	{
		case GL_AMBIENT:	memcpy(l->ambient, params, sizeof(float) * 4);		break;
		case GL_DIFFUSE:	memcpy(l->diffuse, params, sizeof(float) * 4);		break;
		case GL_SPECULAR:	memcpy(l->specular, params, sizeof(float) * 4);		break;

		case GL_POSITION:
		{
			// Positions are transformed by the modelview matrix at specification time
			float eye[4];
			TransformPoint4(TopModelview(), params, eye);
			if (eye[3] == 0.0f)
			{
				float len = sqrtf(eye[0]*eye[0] + eye[1]*eye[1] + eye[2]*eye[2]);
				if (len > 0.0f)
				{
					eye[0] /= len;
					eye[1] /= len;
					eye[2] /= len;
				}
			}
			memcpy(l->position, eye, sizeof(eye));
			break;
		}

		default:
			return;
	}
	gSerialLights++;
}

void FFP_Lightf(GLenum light, GLenum pname, GLfloat param)
{
	(void) light;
	(void) pname;
	(void) param;		// attenuation & spotlights are not used by the game
}

void FFP_LightModelfv(GLenum pname, const GLfloat* params)
{
	if (pname == GL_LIGHT_MODEL_AMBIENT)
	{
		memcpy(gState.lightModelAmbient, params, sizeof(float) * 4);
		gSerialLights++;
	}
	else if (pname == GL_LIGHT_MODEL_TWO_SIDE)
	{
		gState.twoSide = params[0] != 0.0f;
	}
}

void FFP_LightModeli(GLenum pname, GLint param)
{
	if (pname == GL_LIGHT_MODEL_TWO_SIDE)
		gState.twoSide = param != 0;
}

void FFP_Materialfv(GLenum face, GLenum pname, const GLfloat* params)
{
	(void) face;		// front and back share one material

	switch (pname)
	{
		case GL_AMBIENT:		memcpy(gState.matAmbient, params, sizeof(float) * 4);	break;
		case GL_DIFFUSE:		memcpy(gState.matDiffuse, params, sizeof(float) * 4);	break;
		case GL_SPECULAR:		memcpy(gState.matSpecular, params, sizeof(float) * 4);	break;
		case GL_EMISSION:		memcpy(gState.matEmission, params, sizeof(float) * 4);	break;
		case GL_SHININESS:		gState.matShininess = params[0];						break;
		case GL_AMBIENT_AND_DIFFUSE:
			memcpy(gState.matAmbient, params, sizeof(float) * 4);
			memcpy(gState.matDiffuse, params, sizeof(float) * 4);
			break;
		default:
			return;
	}
	gSerialLights++;
}

void FFP_Materialf(GLenum face, GLenum pname, GLfloat param)
{
	if (pname == GL_SHININESS)
	{
		(void) face;
		gState.matShininess = param;
		gSerialLights++;
	}
}

void FFP_ColorMaterial(GLenum face, GLenum mode)
{
	(void) face;
	gState.colorMaterialMode = mode;
}

void FFP_ShadeModel(GLenum mode)
{
	(void) mode;		// smooth shading only
}

/****************************/
/*    ARRAY POINTERS        */
/****************************/

void FFP_VertexPointer(GLint size, GLenum type, GLsizei stride, const void* pointer)
{
	gVertexArray.size = size;
	gVertexArray.type = type;
	gVertexArray.stride = stride;
	gVertexArray.pointer = pointer;
}

void FFP_NormalPointer(GLenum type, GLsizei stride, const void* pointer)
{
	gNormalArray.size = 3;
	gNormalArray.type = type;
	gNormalArray.stride = stride;
	gNormalArray.pointer = pointer;
}

void FFP_ColorPointer(GLint size, GLenum type, GLsizei stride, const void* pointer)
{
	gColorArray.size = size;
	gColorArray.type = type;
	gColorArray.stride = stride;
	gColorArray.pointer = pointer;
}

void FFP_TexCoordPointer(GLint size, GLenum type, GLsizei stride, const void* pointer)
{
	ClientArray* a = &gTexCoordArray[gState.clientActiveUnit];
	a->size = size;
	a->type = type;
	a->stride = stride;
	a->pointer = pointer;
}

/****************************/
/*    QUERIES               */
/****************************/

static bool GetEmulatedFloats(GLenum pname, float* out, int* outCount)
{
	switch (pname)
	{
		case GL_MODELVIEW_MATRIX:
			memcpy(out, TopModelview(), sizeof(float) * 16);
			*outCount = 16;
			return true;

		case GL_PROJECTION_MATRIX:
			memcpy(out, gProjectionStack[gProjectionDepth], sizeof(float) * 16);
			*outCount = 16;
			return true;

		case GL_TEXTURE_MATRIX:
			memcpy(out, gTextureStack[gState.activeUnit][gTextureDepth[gState.activeUnit]], sizeof(float) * 16);
			*outCount = 16;
			return true;

		case GL_CURRENT_COLOR:
			memcpy(out, gState.color, sizeof(float) * 4);
			*outCount = 4;
			return true;

		case GL_MATRIX_MODE:
			out[0] = (float) gState.matrixMode;
			*outCount = 1;
			return true;

		case GL_MAX_TEXTURE_UNITS:
			out[0] = (float) FFP_MAX_TEXTURE_UNITS;
			*outCount = 1;
			return true;

		default:
			return false;
	}
}

void FFP_GetFloatv(GLenum pname, GLfloat* params)
{
	float tmp[16];
	int n = 0;
	if (GetEmulatedFloats(pname, tmp, &n))
		memcpy(params, tmp, sizeof(float) * n);
	else
		glGetFloatv(pname, params);
}

void FFP_GetDoublev(GLenum pname, GLdouble* params)
{
	float tmp[16];
	int n = 0;
	if (!GetEmulatedFloats(pname, tmp, &n))
	{
		glGetFloatv(pname, tmp);
		n = 1;
		if (pname == GL_VIEWPORT || pname == GL_COLOR_CLEAR_VALUE)
			n = 4;
	}
	for (int i = 0; i < n; i++)
		params[i] = tmp[i];
}

void FFP_GetIntegerv(GLenum pname, GLint* params)
{
	switch (pname)
	{
		case GL_MATRIX_MODE:
			params[0] = (GLint) gState.matrixMode;
			return;

		case GL_MAX_TEXTURE_UNITS:
			params[0] = FFP_MAX_TEXTURE_UNITS;
			return;

		default:
			glGetIntegerv(pname, params);
			return;
	}
}

/****************************/
/*    TEXTURES              */
/****************************/

static bool InternalFormatHasAlpha(GLint internalFormat)
{
	switch (internalFormat)
	{
		case 3:
		case GL_RGB:
		case GL_RGB5:
		case GL_RGB8:
		case GL_LUMINANCE:
			return false;
		default:
			return true;
	}
}

void FFP_TexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height,
					GLint border, GLenum format, GLenum type, const void* pixels)
{
	(void) border;

	if (width <= 0 || height <= 0)
		return;

	bool forceOpaque = !InternalFormatHasAlpha(internalFormat);

	if (!pixels)
	{
		glTexImage2D(target, level, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		return;
	}

	if (format == GL_RGBA && type == GL_UNSIGNED_BYTE && !forceOpaque)
	{
		glPixelStorei(GL_UNPACK_ALIGNMENT, gUnpackAlignment);
		glTexImage2D(target, level, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
		return;
	}

	uint8_t* rgba = (uint8_t*) Scratch((size_t) width * (size_t) height * 4);
	if (!rgba)
		return;

	if (!FFP_ConvertPixelsToRGBA8(pixels, width, height, format, type, forceOpaque, gUnpackAlignment, rgba))
	{
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "FFP: unsupported texture upload format 0x%x / type 0x%x", format, type);
		return;
	}

	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTexImage2D(target, level, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glPixelStorei(GL_UNPACK_ALIGNMENT, gUnpackAlignment);
}

void FFP_TexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height,
					   GLenum format, GLenum type, const void* pixels)
{
	if (width <= 0 || height <= 0 || !pixels)
		return;

	if (format == GL_RGBA && type == GL_UNSIGNED_BYTE)
	{
		glTexSubImage2D(target, level, xoffset, yoffset, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
		return;
	}

	uint8_t* rgba = (uint8_t*) Scratch((size_t) width * (size_t) height * 4);
	if (!rgba)
		return;

	if (!FFP_ConvertPixelsToRGBA8(pixels, width, height, format, type, false, gUnpackAlignment, rgba))
	{
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "FFP: unsupported texture update format 0x%x / type 0x%x", format, type);
		return;
	}

	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTexSubImage2D(target, level, xoffset, yoffset, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glPixelStorei(GL_UNPACK_ALIGNMENT, gUnpackAlignment);
}

static GLint MapTexParam(GLenum pname, GLint param)
{
	if ((pname == GL_TEXTURE_WRAP_S || pname == GL_TEXTURE_WRAP_T) && param == GL_CLAMP)
		return GL_CLAMP_TO_EDGE;
	return param;
}

static bool IsSupportedTexParam(GLenum pname)
{
	switch (pname)
	{
		case GL_TEXTURE_MIN_FILTER:
		case GL_TEXTURE_MAG_FILTER:
		case GL_TEXTURE_WRAP_S:
		case GL_TEXTURE_WRAP_T:
		case GL_TEXTURE_MAX_ANISOTROPY_EXT:
			return true;
		default:
			return false;
	}
}

void FFP_TexParameteri(GLenum target, GLenum pname, GLint param)
{
	if (target != GL_TEXTURE_2D || !IsSupportedTexParam(pname))
		return;
	glTexParameteri(target, pname, MapTexParam(pname, param));
}

void FFP_TexParameterf(GLenum target, GLenum pname, GLfloat param)
{
	if (target != GL_TEXTURE_2D || !IsSupportedTexParam(pname))
		return;
	if (pname == GL_TEXTURE_MAX_ANISOTROPY_EXT)
		glTexParameterf(target, pname, param);
	else
		glTexParameteri(target, pname, MapTexParam(pname, (GLint) param));
}

void FFP_PixelStorei(GLenum pname, GLint param)
{
	switch (pname)
	{
		case GL_UNPACK_ALIGNMENT:
			gUnpackAlignment = param;
			glPixelStorei(pname, param);
			break;

		case GL_PACK_ALIGNMENT:
			glPixelStorei(pname, param);
			break;

		default:
			break;			// client storage etc. are meaningless here
	}
}

void FFP_BindTexture(GLenum target, GLuint texture)
{
	if (target != GL_TEXTURE_2D)
		return;
	gState.tex[gState.activeUnit].boundTexture = texture;
	glBindTexture(target, texture);
}

void FFP_DeleteTextures(GLsizei n, const GLuint* textures)
{
	for (GLsizei i = 0; i < n; i++)
	{
		for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
		{
			if (textures[i] != 0 && gState.tex[u].boundTexture == textures[i])
				gState.tex[u].boundTexture = 0;
		}
	}
	glDeleteTextures(n, textures);
}

/****************************/
/*    MISC                  */
/****************************/

void FFP_Hint(GLenum target, GLenum mode)
{
	// Forward only the hints the shader pipeline still has: the fixed-function ones
	// (fog, perspective correction, Apple's transform hint) have nothing to apply to.
	// Core profiles dropped GL_GENERATE_MIPMAP_HINT (macOS's gl3.h doesn't define it).
#if N2_GLES3
	if (target == GL_GENERATE_MIPMAP_HINT || target == GL_FRAGMENT_SHADER_DERIVATIVE_HINT)
#else
	if (target == GL_FRAGMENT_SHADER_DERIVATIVE_HINT)
#endif
		glHint(target, mode);
}

void FFP_LineWidth(GLfloat width)
{
	if (width < gLineWidthRange[0])
		width = gLineWidthRange[0];
	if (width > gLineWidthRange[1])
		width = gLineWidthRange[1];
	glLineWidth(width);
}

void FFP_PolygonMode(GLenum face, GLenum mode)
{
#if N2_GLES3
	(void) face;
	(void) mode;
#else
	glPolygonMode(GL_FRONT_AND_BACK, mode);
	(void) face;
#endif
}

void FFP_DrawBuffer(GLenum buffer)
{
#if N2_GLES3
	(void) buffer;		// no quad-buffered stereo on ES; the default framebuffer is always GL_BACK
#else
	if (buffer == GL_BACK_LEFT || buffer == GL_BACK_RIGHT || buffer == GL_BACK)
		glDrawBuffer(GL_BACK);
	else if (buffer == GL_FRONT_LEFT || buffer == GL_FRONT_RIGHT || buffer == GL_FRONT)
		glDrawBuffer(GL_FRONT);
#endif
}

void FFP_PushAttrib(GLbitfield mask)
{
	(void) mask;		// always saves everything we track

	if (gAttribDepth >= ATTRIB_STACK_DEPTH)
	{
		SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "FFP: attribute stack overflow");
		return;
	}

	AttribSnapshot* s = &gAttribStack[gAttribDepth++];
	s->ffp = gState;
	s->blend = glIsEnabled(GL_BLEND);
	s->depthTest = glIsEnabled(GL_DEPTH_TEST);
	s->cullFace = glIsEnabled(GL_CULL_FACE);
	s->scissorTest = glIsEnabled(GL_SCISSOR_TEST);
	glGetBooleanv(GL_DEPTH_WRITEMASK, &s->depthMask);
	glGetBooleanv(GL_COLOR_WRITEMASK, s->colorMask);
	glGetIntegerv(GL_BLEND_SRC_RGB, &s->blendSrc);
	glGetIntegerv(GL_BLEND_DST_RGB, &s->blendDst);
	glGetIntegerv(GL_VIEWPORT, s->viewport);
}

void FFP_PopAttrib(void)
{
	if (gAttribDepth <= 0)
	{
		SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "FFP: attribute stack underflow");
		return;
	}

	const AttribSnapshot* s = &gAttribStack[--gAttribDepth];

	int activeUnit = gState.activeUnit;
	GLenum matrixMode = gState.matrixMode;
	GLuint bound[FFP_MAX_TEXTURE_UNITS];
	for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
		bound[u] = gState.tex[u].boundTexture;

	gState = s->ffp;

	// texture bindings and selectors aren't part of the attribute groups we restore
	for (int u = 0; u < FFP_MAX_TEXTURE_UNITS; u++)
		gState.tex[u].boundTexture = bound[u];
	gState.activeUnit = activeUnit;
	gState.matrixMode = matrixMode;

	if (s->blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
	if (s->depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
	if (s->cullFace) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
	if (s->scissorTest) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
	glDepthMask(s->depthMask);
	glColorMask(s->colorMask[0], s->colorMask[1], s->colorMask[2], s->colorMask[3]);
	glBlendFunc((GLenum) s->blendSrc, (GLenum) s->blendDst);
	glViewport(s->viewport[0], s->viewport[1], s->viewport[2], s->viewport[3]);

	gSerialLights++;
	gSerialFog++;
	gSerialAlpha++;
}
