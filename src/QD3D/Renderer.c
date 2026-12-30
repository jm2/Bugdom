// RENDERER.C
// (C)2021 Iliyas Jorio
// Shader-based OpenGL ES 3.0 / OpenGL 3.3 core port: (C)2026 Bugdom port contributors
// This file is part of Bugdom. https://github.com/jorio/bugdom
//
// This renderer used to drive the OpenGL 1.x/2.x fixed-function pipeline. It now
// emulates exactly the subset of that pipeline Bugdom relies on with a pair of
// GLSL programs, so the same code runs on desktop OpenGL 3.3 core (4.1 on macOS),
// OpenGL ES 3.0 (Android, Apple TV) and ANGLE-on-Metal (iOS):
//
//  - up to MAX_FILL_LIGHTS directional lights + scene ambient, GL_COLOR_MATERIAL
//    (AMBIENT_AND_DIFFUSE) and GL_NORMALIZE;
//  - linear eye-plane fog;
//  - GL_MODULATE texturing and alpha test (GL_GREATER 0.4999);
//  - the projection/modelview matrix stacks, kept on the CPU.
//
// Vertex data still lives in client memory (TQ3TriMeshData); it is streamed into
// a ring of VBO/IBO space at draw time.


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"
#include "renderer_math.h"
#include <SDL3/SDL.h>
#include <QD3D.h>

#if defined(BUGDOM_IOS_ANGLE)
#include "gl_context_angle.h"
#endif


#pragma mark -

/****************************/
/*    PROTOTYPES            */
/****************************/

typedef struct RendererState
{
	GLuint		boundTexture;
	bool		cullFace;
	GLenum		cullFaceMode;
	bool		blend;
	bool		blendFuncIsAdditive;
	bool		depthMask;
	GLenum		depthFunc;
	GLboolean	colorMask;
	bool		sceneHasFog;
	const TQ3Matrix4x4*	currentTransform;
} RendererState;

typedef struct MeshQueueEntry
{
	const TQ3TriMeshData*	mesh;
	const TQ3Matrix4x4*		transform;	// may be NULL
	const RenderModifiers*	mods;		// may be NULL
	float					depth;		// used to determine draw order
	bool					meshIsTransparent;
} MeshQueueEntry;

#define MESHQUEUE_MAX_SIZE 4096

static MeshQueueEntry		gMeshQueueEntryPool[MESHQUEUE_MAX_SIZE];
static MeshQueueEntry*		gMeshQueuePtrs[MESHQUEUE_MAX_SIZE];
static int					gMeshQueueSize = 0;
static bool					gFrameStarted = false;

static int DrawOrderComparator(void const* a_void, void const* b_void);

static void BeginDepthPass(const MeshQueueEntry* entry);
static void BeginShadingPass(const MeshQueueEntry* entry);
static void PrepareOpaqueShading(const MeshQueueEntry* entry);
static void PrepareAlphaShading(const MeshQueueEntry* entry);
static void SendGeometry(const MeshQueueEntry* entry);
static void ReserveStreamRoomForMesh(const TQ3TriMeshData* mesh);

static void Render_InitGLResources(void);
static void Render_DisposeGLResources(void);


#pragma mark -

/****************************/
/*    CONSTANTS             */
/****************************/

const TQ3Point3D kQ3Point3D_Zero = {0, 0, 0};

static const RenderModifiers kDefaultRenderMods =
{
	.statusBits = 0,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = 0,
};

const RenderModifiers kDefaultRenderMods_UI =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_UI
};

static const RenderModifiers kDefaultRenderMods_FadeOverlay =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_FadeOverlay
};

const RenderModifiers kDefaultRenderMods_DebugUI =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE | STATUS_BIT_KEEPBACKFACES | STATUS_BIT_DONTCULL,
	.diffuseColor = {1,1,1,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_DebugUI
};

const RenderModifiers kDefaultRenderMods_Pillarbox =
{
	.statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE | STATUS_BIT_KEEPBACKFACES | STATUS_BIT_DONTCULL,
	.diffuseColor = {0,0,0,1},
	.autoFadeFactor = 1.0f,
	.drawOrder = kDrawOrder_DebugUI
};

// Alpha test reference value (glAlphaFunc(GL_GREATER, 0.4999f) in the fixed-function renderer)
#define ALPHA_TEST_REF		"0.4999"

#define MATRIX_STACK_DEPTH	4

#define INITIAL_STREAM_VBO_BYTES	(4 * 1024 * 1024)
#define INITIAL_STREAM_IBO_BYTES	(1 * 1024 * 1024)
#define STREAM_ALIGNMENT			16

#define DEBUG_LINES_MAX_VERTICES	8192

enum
{
	kAttrib_Position	= 0,
	kAttrib_Normal		= 1,
	kAttrib_TexCoord	= 2,
	kAttrib_Color		= 3,
	kNumAttribs
};

enum
{
	kShader_Opaque,			// no discard: keeps early-Z on tile-based mobile GPUs
	kShader_AlphaTest,
	kNumShaders
};

#pragma mark -

/****************************/
/*    SHADERS               */
/****************************/

#if BUGDOM_GLES3
#define SHADER_HEADER "#version 300 es\nprecision highp float;\nprecision highp int;\n"
#else
#define SHADER_HEADER "#version 330 core\n"
#endif

#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)

static const char* const kVertexShaderSource =
	"#define MAX_LIGHTS " STRINGIFY(MAX_FILL_LIGHTS) "\n"
	"layout(location = 0) in vec3 aPosition;\n"
	"layout(location = 1) in vec3 aNormal;\n"
	"layout(location = 2) in vec2 aTexCoord;\n"
	"layout(location = 3) in vec4 aColor;\n"
	"uniform mat4 uModelView;\n"
	"uniform mat4 uProjection;\n"
	"uniform mat3 uNormalMatrix;\n"
	"uniform int uLighting;\n"
	"uniform int uUseVertexColor;\n"
	"uniform vec4 uCurrentColor;\n"
	"uniform vec4 uVertexColorMultiplier;\n"
	"uniform vec3 uSceneAmbient;\n"
	"uniform int uNumLights;\n"
	"uniform vec3 uLightDirEye[MAX_LIGHTS];\n"
	"uniform vec3 uLightDiffuse[MAX_LIGHTS];\n"
	"out vec4 vColor;\n"
	"out vec2 vTexCoord;\n"
	"out float vFogDepth;\n"
	"void main()\n"
	"{\n"
	"	vec4 eyePos = uModelView * vec4(aPosition, 1.0);\n"
	"	gl_Position = uProjection * eyePos;\n"
	"	vFogDepth = abs(eyePos.z);\n"				// GL_EYE_PLANE_ABSOLUTE fog distance
	"	vTexCoord = aTexCoord;\n"
	"	vec4 baseColor = (uUseVertexColor != 0) ? aColor * uVertexColorMultiplier : uCurrentColor;\n"
	"	if (uLighting != 0)\n"
	"	{\n"
	"		vec3 n = uNormalMatrix * aNormal;\n"
	"		float lenSq = dot(n, n);\n"
	"		if (lenSq > 0.0) n *= inversesqrt(lenSq);\n"		// GL_NORMALIZE
	"		vec3 light = uSceneAmbient;\n"
	"		for (int i = 0; i < MAX_LIGHTS; i++)\n"
	"		{\n"
	"			if (i < uNumLights)\n"
	"				light += uLightDiffuse[i] * max(dot(n, uLightDirEye[i]), 0.0);\n"
	"		}\n"
	"		vColor = vec4(clamp(baseColor.rgb * light, 0.0, 1.0), clamp(baseColor.a, 0.0, 1.0));\n"
	"	}\n"
	"	else\n"
	"	{\n"
	"		vColor = clamp(baseColor, 0.0, 1.0);\n"
	"	}\n"
	"}\n";

static const char* const kFragmentShaderSource =
	"in vec4 vColor;\n"
	"in vec2 vTexCoord;\n"
	"in float vFogDepth;\n"
	"uniform sampler2D uTexture;\n"
	"uniform int uTextured;\n"
	"uniform int uFog;\n"
	"uniform vec2 uFogRange;\n"				// x = start, y = 1/(end-start)
	"uniform vec3 uFogColor;\n"
	"out vec4 oFragColor;\n"
	"void main()\n"
	"{\n"
	"	vec4 color = vColor;\n"
	"	if (uTextured != 0)\n"
	"		color *= texture(uTexture, vTexCoord);\n"		// GL_MODULATE
	"	if (uFog != 0)\n"
	"	{\n"
	"		float f = clamp(1.0 - (vFogDepth - uFogRange.x) * uFogRange.y, 0.0, 1.0);\n"
	"		color.rgb = mix(uFogColor, color.rgb, f);\n"
	"	}\n"
	"#if ALPHA_TEST\n"
	"	if (!(color.a > " ALPHA_TEST_REF ")) discard;\n"
	"#endif\n"
	"	oFragColor = color;\n"
	"}\n";

#pragma mark -

/****************************/
/*    VARIABLES             */
/****************************/

typedef struct ShaderProgram
{
	GLuint		program;

	GLint		uModelView;
	GLint		uProjection;
	GLint		uNormalMatrix;
	GLint		uLighting;
	GLint		uUseVertexColor;
	GLint		uCurrentColor;
	GLint		uVertexColorMultiplier;
	GLint		uSceneAmbient;
	GLint		uNumLights;
	GLint		uLightDirEye;
	GLint		uLightDiffuse;
	GLint		uTexture;
	GLint		uTextured;
	GLint		uFog;
	GLint		uFogRange;
	GLint		uFogColor;

	// Uniform values last uploaded to this program (-1 / NaN-free sentinels force first upload)
	uint32_t	projectionGen;
	uint32_t	modelViewGen;
	uint32_t	normalMatrixGen;
	uint32_t	lightsGen;
	uint32_t	fogGen;
	int			lighting;
	int			useVertexColor;
	int			textured;
	int			fog;
	float		currentColor[4];
	float		vertexColorMultiplier[4];
} ShaderProgram;

// What the next draw call wants. Uploaded lazily to whichever program is bound.
typedef struct ShadingRequest
{
	bool		alphaTest;
	int			lighting;
	int			useVertexColor;
	int			textured;
	int			fog;
	float		currentColor[4];
	float		vertexColorMultiplier[4];
} ShadingRequest;

static SDL_GLContext gGLContext = NULL;
static bool gGLResourcesReady = false;

static RendererState gState;

static ShaderProgram gShaders[kNumShaders];
static int gBoundShader = -1;
static ShadingRequest gShading;

static GLuint gStreamVAO = 0;
static GLuint gStreamVBO = 0;
static GLuint gStreamIBO = 0;
static size_t gStreamVBOCapacity = 0;
static size_t gStreamIBOCapacity = 0;
static size_t gStreamVBOOffset = 0;
static size_t gStreamIBOOffset = 0;
static bool gAttribEnabled[kNumAttribs];

// Matrix state (column-major)
static float gProjection[16];
static float gViewMatrix[16];			// "modelview" without the per-mesh transform
static float gModelView[16];			// view * current mesh transform
static float gNormalMatrix[9];
static uint32_t gProjectionGen = 1;
static uint32_t gModelViewGen = 1;
static uint32_t gNormalMatrixGen = 0;	// == gModelViewGen when gNormalMatrix is up to date

static float gMatrixStackProjection[MATRIX_STACK_DEPTH][16];
static float gMatrixStackView[MATRIX_STACK_DEPTH][16];
static int gMatrixStackDepth = 0;

// Lighting state
static float gSceneAmbient[3] = { 0.2f, 0.2f, 0.2f };		// GL default GL_LIGHT_MODEL_AMBIENT
static int gNumFillLights = 0;
static float gLightDirEye[MAX_FILL_LIGHTS][3];
static float gLightDiffuse[MAX_FILL_LIGHTS][3];
static uint32_t gLightsGen = 1;

// Fog state
static float gFogStart = 0;
static float gFogEnd = 1;
static float gFogColor[3] = { 0, 0, 0 };
static uint32_t gFogGen = 1;

// Texture opacity bookkeeping: textures created with a GL_RGB internal format must
// sample alpha=1, so later partial updates force alpha too.
static uint8_t* gTextureIsOpaque = NULL;
static size_t gTextureIsOpaqueCapacity = 0;

// Scratch buffer for CPU pixel conversion
static uint8_t* gConversionBuffer = NULL;
static size_t gConversionBufferCapacity = 0;

// Debug lines
static GLenum gDebugLinesMode = GL_LINES;
static int gDebugLinesCount = 0;
static float gDebugLinesBuffer[DEBUG_LINES_MAX_VERTICES * 3];

float gGammaFadeFactor = 1.0f;

static TQ3TriMeshData* gFullscreenQuad = nil;

#pragma mark -

/****************************/
/*    STATE HELPERS         */
/****************************/

static inline void SetCullFace(bool enable)
{
	if (enable != gState.cullFace)
	{
		if (enable)
			glEnable(GL_CULL_FACE);
		else
			glDisable(GL_CULL_FACE);
		gState.cullFace = enable;
	}
}

static inline void SetCullFaceMode(GLenum mode)
{
	if (mode != gState.cullFaceMode)
	{
		glCullFace(mode);
		gState.cullFaceMode = mode;
	}
}

static inline void SetBlend(bool enable)
{
	if (enable != gState.blend)
	{
		if (enable)
			glEnable(GL_BLEND);
		else
			glDisable(GL_BLEND);
		gState.blend = enable;
	}
}

static inline void SetBlendAdditive(bool additive)
{
	if (additive != gState.blendFuncIsAdditive)
	{
		if (additive)
			glBlendFunc(GL_SRC_ALPHA, GL_ONE);
		else
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		gState.blendFuncIsAdditive = additive;
	}
}

static inline void SetDepthMask(bool enable)
{
	if (enable != gState.depthMask)
	{
		glDepthMask(enable ? GL_TRUE : GL_FALSE);
		gState.depthMask = enable;
	}
}

static inline void SetDepthFunc(GLenum func)
{
	if (func != gState.depthFunc)
	{
		glDepthFunc(func);
		gState.depthFunc = func;
	}
}

static inline void SetColorMask(GLboolean enable)
{
	if (enable != gState.colorMask)
	{
		glColorMask(enable, enable, enable, enable);
		gState.colorMask = enable;
	}
}

static inline void SetColor4f(float* dst, float r, float g, float b, float a)
{
	dst[0] = r;
	dst[1] = g;
	dst[2] = b;
	dst[3] = a;
}

#pragma mark -

//=======================================================================================================

/****************************/
/*    API IMPLEMENTATION    */
/****************************/

#if _DEBUG
void DoFatalGLError(GLenum error, const char* file, int line)
{
	static char alertbuf[1024];
	SDL_snprintf(alertbuf, sizeof(alertbuf), "OpenGL error 0x%x\nin %s:%d", error, file, line);
	DoFatalAlert(alertbuf);
}
#endif

void Render_CreateContext(void)
{
#if defined(BUGDOM_IOS_ANGLE)
	int aaLevel = gCurrentAntialiasingLevel;
	bool created = GLContextANGLE_Create(gSDLWindow, &aaLevel);
	GAME_ASSERT_MESSAGE(created, "Couldn't create ANGLE OpenGL ES context");
	gCurrentAntialiasingLevel = aaLevel;
	gGLContext = (SDL_GLContext) GLContextANGLE_GetContext();
#else
	gGLContext = SDL_GL_CreateContext(gSDLWindow);
	GAME_ASSERT_MESSAGE(gGLContext, SDL_GetError());
#endif

	// On Windows, proc addresses are only valid for the current context,
	// so we must get proc addresses everytime we recreate the context.
	if (!GL_LoadFunctions())
	{
		DoFatalAlert("This computer's graphics driver doesn't support OpenGL 3.3.");
	}

	SDL_Log("OpenGL: %s / %s / GLSL %s",
			(const char*) glGetString(GL_VERSION),
			(const char*) glGetString(GL_RENDERER),
			(const char*) glGetString(GL_SHADING_LANGUAGE_VERSION));

	Render_InitGLResources();
}

void Render_DeleteContext(void)
{
	if (gGLContext)
	{
		Render_DisposeGLResources();
#if defined(BUGDOM_IOS_ANGLE)
		GLContextANGLE_Destroy();
#else
		SDL_GL_DestroyContext(gGLContext);
#endif
		gGLContext = NULL;
	}
}

bool Render_CanDraw(void)
{
#if defined(BUGDOM_IOS_ANGLE)
	if (GLContextANGLE_IsBackgrounded())
		return false;
#endif
	return gGLContext != NULL;
}

static bool MakeContextCurrent(void)
{
#if defined(BUGDOM_IOS_ANGLE)
	return GLContextANGLE_MakeCurrent();
#else
	return SDL_GL_MakeCurrent(gSDLWindow, gGLContext);
#endif
}

void Render_SwapWindow(void)
{
#if defined(BUGDOM_IOS_ANGLE)
	GLContextANGLE_SwapWindow();
#else
	SDL_GL_SwapWindow(gSDLWindow);
#endif
}

void Render_SetSwapInterval(int interval)
{
#if defined(BUGDOM_IOS_ANGLE)
	GLContextANGLE_SetSwapInterval(interval);
#else
	if (!SDL_GL_SetSwapInterval(interval) && interval != 0)
		SDL_Log("Couldn't set swap interval %d: %s", interval, SDL_GetError());
#endif
}

void Render_WillEnterBackground(void)
{
#if defined(BUGDOM_IOS_ANGLE)
	GLContextANGLE_WillEnterBackground();
#else
	if (gGLContext && MakeContextCurrent())
		glFinish();
#endif
}

void Render_DidEnterForeground(void)
{
#if defined(BUGDOM_IOS_ANGLE)
	GLContextANGLE_DidEnterForeground();
#endif
}

void Render_SetDefaultModifiers(RenderModifiers* dest)
{
	SDL_memcpy(dest, &kDefaultRenderMods, sizeof(RenderModifiers));
}

#pragma mark -

/****************************/
/*    GL RESOURCES          */
/****************************/

static GLuint CompileShader(GLenum type, const char* const* sources, GLsizei numSources, const char* label)
{
	GLuint shader = glCreateShader(type);
	GAME_ASSERT_MESSAGE(shader, "glCreateShader failed");

	glShaderSource(shader, numSources, (const GLchar* const*) sources, NULL);
	glCompileShader(shader);

	GLint compiled = GL_FALSE;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
	if (!compiled)
	{
		char infoLog[1024];
		GLsizei len = 0;
		glGetShaderInfoLog(shader, (GLsizei) sizeof(infoLog) - 1, &len, infoLog);
		len = SDL_clamp(len, 0, (GLsizei) sizeof(infoLog) - 1);
		infoLog[len] = '\0';
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "Shader compile error (%s): %s", label, infoLog);
		glDeleteShader(shader);
		DoFatalAlert("OpenGL shader compile failed (%s): %s", label, infoLog);
	}
	return shader;
}

static GLuint LinkProgram(GLuint vs, GLuint fs, const char* label)
{
	GLuint prog = glCreateProgram();
	GAME_ASSERT_MESSAGE(prog, "glCreateProgram failed");

	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	glLinkProgram(prog);

	GLint linked = GL_FALSE;
	glGetProgramiv(prog, GL_LINK_STATUS, &linked);
	if (!linked)
	{
		char infoLog[1024];
		GLsizei len = 0;
		glGetProgramInfoLog(prog, (GLsizei) sizeof(infoLog) - 1, &len, infoLog);
		len = SDL_clamp(len, 0, (GLsizei) sizeof(infoLog) - 1);
		infoLog[len] = '\0';
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "Shader link error (%s): %s", label, infoLog);
		glDeleteProgram(prog);
		DoFatalAlert("OpenGL shader link failed (%s): %s", label, infoLog);
	}
	return prog;
}

static void InitShaderProgram(ShaderProgram* sp, GLuint prog)
{
	SDL_memset(sp, 0, sizeof(*sp));
	sp->program = prog;
	sp->uModelView				= glGetUniformLocation(prog, "uModelView");
	sp->uProjection				= glGetUniformLocation(prog, "uProjection");
	sp->uNormalMatrix			= glGetUniformLocation(prog, "uNormalMatrix");
	sp->uLighting				= glGetUniformLocation(prog, "uLighting");
	sp->uUseVertexColor			= glGetUniformLocation(prog, "uUseVertexColor");
	sp->uCurrentColor			= glGetUniformLocation(prog, "uCurrentColor");
	sp->uVertexColorMultiplier	= glGetUniformLocation(prog, "uVertexColorMultiplier");
	sp->uSceneAmbient			= glGetUniformLocation(prog, "uSceneAmbient");
	sp->uNumLights				= glGetUniformLocation(prog, "uNumLights");
	sp->uLightDirEye			= glGetUniformLocation(prog, "uLightDirEye");
	sp->uLightDiffuse			= glGetUniformLocation(prog, "uLightDiffuse");
	sp->uTexture				= glGetUniformLocation(prog, "uTexture");
	sp->uTextured				= glGetUniformLocation(prog, "uTextured");
	sp->uFog					= glGetUniformLocation(prog, "uFog");
	sp->uFogRange				= glGetUniformLocation(prog, "uFogRange");
	sp->uFogColor				= glGetUniformLocation(prog, "uFogColor");

	// Force first upload of everything
	sp->lighting = -1;
	sp->useVertexColor = -1;
	sp->textured = -1;
	sp->fog = -1;
	sp->currentColor[0] = -1;
	sp->vertexColorMultiplier[0] = -1;

	glUseProgram(prog);
	glUniform1i(sp->uTexture, 0);
}

static void Render_InitGLResources(void)
{
	SDL_memset(gShaders, 0, sizeof(gShaders));
	gBoundShader = -1;

	const char* vsSources[] = { SHADER_HEADER, kVertexShaderSource };
	GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSources, 2, "vertex");

	for (int i = 0; i < kNumShaders; i++)
	{
		const char* fsSources[] =
		{
			SHADER_HEADER,
			i == kShader_AlphaTest ? "#define ALPHA_TEST 1\n" : "#define ALPHA_TEST 0\n",
			kFragmentShaderSource
		};
		const char* label = i == kShader_AlphaTest ? "fragment (alpha test)" : "fragment (opaque)";
		GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSources, 3, label);
		GLuint prog = LinkProgram(vs, fs, label);
		glDeleteShader(fs);
		InitShaderProgram(&gShaders[i], prog);
	}
	glDeleteShader(vs);

	glUseProgram(gShaders[kShader_Opaque].program);
	gBoundShader = kShader_Opaque;

	// Streaming geometry buffers. A VAO is mandatory in core profiles.
	glGenVertexArrays(1, &gStreamVAO);
	glBindVertexArray(gStreamVAO);

	glGenBuffers(1, &gStreamVBO);
	glGenBuffers(1, &gStreamIBO);

	gStreamVBOCapacity = INITIAL_STREAM_VBO_BYTES;
	gStreamIBOCapacity = INITIAL_STREAM_IBO_BYTES;
	gStreamVBOOffset = 0;
	gStreamIBOOffset = 0;

	glBindBuffer(GL_ARRAY_BUFFER, gStreamVBO);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr) gStreamVBOCapacity, NULL, GL_STREAM_DRAW);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gStreamIBO);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr) gStreamIBOCapacity, NULL, GL_STREAM_DRAW);

	for (int i = 0; i < kNumAttribs; i++)
	{
		glDisableVertexAttribArray(i);
		gAttribEnabled[i] = false;
	}

	// Constant attribute values when the arrays are disabled (fixed-function defaults)
	glVertexAttrib3f(kAttrib_Normal, 0.0f, 0.0f, 1.0f);
	glVertexAttrib2f(kAttrib_TexCoord, 0.0f, 0.0f);
	glVertexAttrib4f(kAttrib_Color, 1.0f, 1.0f, 1.0f, 1.0f);

	glActiveTexture(GL_TEXTURE0);

	RenderMath_Identity(gProjection);
	RenderMath_Identity(gViewMatrix);
	RenderMath_Identity(gModelView);
	gProjectionGen++;
	gModelViewGen++;
	gMatrixStackDepth = 0;

	gGLResourcesReady = true;

	CHECK_GL_ERROR();
}

static void Render_DisposeGLResources(void)
{
	if (!gGLResourcesReady)
		return;

	MakeContextCurrent();

	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	glDeleteBuffers(1, &gStreamVBO);
	glDeleteBuffers(1, &gStreamIBO);
	glDeleteVertexArrays(1, &gStreamVAO);
	gStreamVBO = 0;
	gStreamIBO = 0;
	gStreamVAO = 0;

	glUseProgram(0);
	for (int i = 0; i < kNumShaders; i++)
	{
		glDeleteProgram(gShaders[i].program);
		gShaders[i].program = 0;
	}
	gBoundShader = -1;

	SDL_free(gTextureIsOpaque);
	gTextureIsOpaque = NULL;
	gTextureIsOpaqueCapacity = 0;

	SDL_free(gConversionBuffer);
	gConversionBuffer = NULL;
	gConversionBufferCapacity = 0;

	gGLResourcesReady = false;
}

#pragma mark -

void Render_InitState(const TQ3ColorRGBA* clearColor)
{
	GAME_ASSERT(gGLResourcesReady);

	glEnable(GL_DEPTH_TEST);

	glEnable(GL_CULL_FACE);
	gState.cullFace = true;

	glCullFace(GL_BACK);
	gState.cullFaceMode = GL_BACK;

	glDisable(GL_BLEND);
	gState.blend = false;

	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	gState.blendFuncIsAdditive = false;

	glDepthMask(GL_TRUE);
	gState.depthMask = true;

	glDepthFunc(GL_LESS);
	gState.depthFunc = GL_LESS;

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	gState.colorMask = GL_TRUE;

	gState.boundTexture = 0;
	gState.sceneHasFog = false;
	gState.currentTransform = NULL;

	SDL_memset(&gShading, 0, sizeof(gShading));
	SetColor4f(gShading.currentColor, 1, 1, 1, 1);
	SetColor4f(gShading.vertexColorMultiplier, 1, 1, 1, 1);

	glClearColor(clearColor->r, clearColor->g, clearColor->b, 1.0f);

	glFrontFace(GL_CCW);

	// Set up mesh queue
	gMeshQueueSize = 0;
	SDL_memset(gMeshQueuePtrs, 0, sizeof(gMeshQueuePtrs));

	// Set up fullscreen overlay quad
	if (!gFullscreenQuad)
	{
		gFullscreenQuad = MakeQuadMesh_UI(0, 0, GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT, 0, 0, 1, 1);
	}

	// Clear the buffers
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	CHECK_GL_ERROR();
}

void Render_EndScene(void)
{
	if (gFullscreenQuad)
	{
		Q3TriMeshData_Dispose(gFullscreenQuad);
		gFullscreenQuad = NULL;
	}
}

void Render_EnableFog(
		float camHither,
		float camYon,
		float fogHither,
		float fogYon,
		TQ3ColorRGBA fogColor)
{
	(void) camHither;

	gFogStart = fogHither * camYon;
	gFogEnd = fogYon * camYon;
	gFogColor[0] = fogColor.r;
	gFogColor[1] = fogColor.g;
	gFogColor[2] = fogColor.b;
	gFogGen++;
	gState.sceneHasFog = true;
}

void Render_DisableFog(void)
{
	gState.sceneHasFog = false;
}

#pragma mark -

/****************************/
/*    MATRICES & LIGHTS     */
/****************************/

static void SetCurrentModelView(const float* m)
{
	SDL_memcpy(gModelView, m, sizeof(gModelView));
	gModelViewGen++;
}

void Render_SetProjectionMatrix(const TQ3Matrix4x4* projection)
{
	SDL_memcpy(gProjection, &projection->value[0][0], sizeof(gProjection));
	gProjectionGen++;
}

void Render_SetViewMatrix(const TQ3Matrix4x4* worldToView)
{
	gState.currentTransform = NULL;
	SDL_memcpy(gViewMatrix, &worldToView->value[0][0], sizeof(gViewMatrix));
	SetCurrentModelView(gViewMatrix);
}

void Render_SetAmbientLight(const TQ3ColorRGB* ambient)
{
	gSceneAmbient[0] = ambient->r;
	gSceneAmbient[1] = ambient->g;
	gSceneAmbient[2] = ambient->b;
	gLightsGen++;
}

void Render_SetNumFillLights(int numLights)
{
	gNumFillLights = SDL_clamp(numLights, 0, MAX_FILL_LIGHTS);
	gLightsGen++;
}

void Render_SetFillLightDirection(int lightIndex, const TQ3Vector3D* fillDirection)
{
	GAME_ASSERT(lightIndex >= 0 && lightIndex < MAX_FILL_LIGHTS);

	// Negate the vector: GL lights point from the surface toward the light
	float dir[3] = { -fillDirection->x, -fillDirection->y, -fillDirection->z };

	// Like glLightfv(GL_POSITION), transform by the current modelview matrix
	RenderMath_TransformDirection(gModelView, dir, gLightDirEye[lightIndex]);
	gLightsGen++;
}

void Render_SetFillLightColor(int lightIndex, const TQ3ColorRGB* diffuse)
{
	GAME_ASSERT(lightIndex >= 0 && lightIndex < MAX_FILL_LIGHTS);
	gLightDiffuse[lightIndex][0] = diffuse->r;
	gLightDiffuse[lightIndex][1] = diffuse->g;
	gLightDiffuse[lightIndex][2] = diffuse->b;
	gLightsGen++;
}

// Any per-mesh transform still applied gets re-applied by the next SendGeometry.
static void ForgetCurrentTransform(void)
{
	if (gState.currentTransform)
	{
		SetCurrentModelView(gViewMatrix);
		gState.currentTransform = NULL;
	}
}

static void PushMatrices(void)
{
	GAME_ASSERT(gMatrixStackDepth < MATRIX_STACK_DEPTH);
	ForgetCurrentTransform();
	SDL_memcpy(gMatrixStackProjection[gMatrixStackDepth], gProjection, sizeof(gProjection));
	SDL_memcpy(gMatrixStackView[gMatrixStackDepth], gViewMatrix, sizeof(gViewMatrix));
	gMatrixStackDepth++;
}

static void PopMatrices(void)
{
	GAME_ASSERT(gMatrixStackDepth > 0);
	ForgetCurrentTransform();
	gMatrixStackDepth--;
	SDL_memcpy(gProjection, gMatrixStackProjection[gMatrixStackDepth], sizeof(gProjection));
	SDL_memcpy(gViewMatrix, gMatrixStackView[gMatrixStackDepth], sizeof(gViewMatrix));
	gProjectionGen++;
	SetCurrentModelView(gViewMatrix);
}

static void LoadOrtho(float left, float right, float bottom, float top, float zNear, float zFar)
{
	PushMatrices();
	RenderMath_Ortho(gProjection, left, right, bottom, top, zNear, zFar);
	gProjectionGen++;
	RenderMath_Identity(gViewMatrix);
	SetCurrentModelView(gViewMatrix);
}

#pragma mark -

/****************************/
/*    TEXTURES              */
/****************************/

void Render_BindTexture(GLuint textureName)
{
	if (gState.boundTexture != textureName)
	{
		glBindTexture(GL_TEXTURE_2D, textureName);
		gState.boundTexture = textureName;
	}
}

static void SetTextureOpaque(GLuint textureName, bool opaque)
{
	if (textureName >= gTextureIsOpaqueCapacity)
	{
		size_t newCapacity = SDL_max(256, gTextureIsOpaqueCapacity * 2);
		while (newCapacity <= textureName)
			newCapacity *= 2;
		uint8_t* grown = SDL_realloc(gTextureIsOpaque, newCapacity);
		GAME_ASSERT(grown);
		SDL_memset(grown + gTextureIsOpaqueCapacity, 0, newCapacity - gTextureIsOpaqueCapacity);
		gTextureIsOpaque = grown;
		gTextureIsOpaqueCapacity = newCapacity;
	}
	gTextureIsOpaque[textureName] = opaque ? 1 : 0;
}

static bool IsTextureOpaque(GLuint textureName)
{
	return textureName < gTextureIsOpaqueCapacity && gTextureIsOpaque[textureName];
}

static const uint8_t* ConvertPixels(
		int width,
		int height,
		GLenum bufferFormat,
		GLenum bufferType,
		const GLvoid* pixels,
		int rowLength,
		bool forceOpaque)
{
	int pixelFormat = RenderMath_ClassifyPixelFormat(bufferFormat, bufferType);
	GAME_ASSERT_MESSAGE(pixelFormat != kRenderPixelFormat_Unsupported, "Unsupported texture pixel format");

	// Fast path: tightly packed RGBA bytes that don't need alpha forcing
	if (pixelFormat == kRenderPixelFormat_RGBA8_Bytes && !forceOpaque && (rowLength == 0 || rowLength == width))
		return pixels;

	size_t needed = (size_t) width * (size_t) height * 4;
	if (needed > gConversionBufferCapacity)
	{
		uint8_t* grown = SDL_realloc(gConversionBuffer, needed);
		GAME_ASSERT(grown);
		gConversionBuffer = grown;
		gConversionBufferCapacity = needed;
	}

	RenderMath_ConvertToRGBA8(pixelFormat, pixels, width, height, rowLength, forceOpaque, gConversionBuffer);
	return gConversionBuffer;
}

GLuint Render_LoadTexture(
		GLenum internalFormat,
		int width,
		int height,
		GLenum bufferFormat,
		GLenum bufferType,
		const GLvoid* pixels,
		RendererTextureFlags flags)
{
	GAME_ASSERT(gGLContext);

	GLuint textureName;

	glGenTextures(1, &textureName);
	CHECK_GL_ERROR();

	Render_BindTexture(textureName);				// this is now the currently active texture
	CHECK_GL_ERROR();

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, !gGamePrefs.lowDetail? GL_LINEAR: GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, !gGamePrefs.lowDetail? GL_LINEAR: GL_NEAREST);

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (flags & kRendererTextureFlags_ClampU) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (flags & kRendererTextureFlags_ClampV) ? GL_CLAMP_TO_EDGE : GL_REPEAT);

	// A GL_RGB internal format makes the texture sample alpha=1 regardless of the source data.
	bool opaque = internalFormat == GL_RGB;
	SetTextureOpaque(textureName, opaque);

	const GLvoid* rgba = NULL;
	if (pixels)
		rgba = ConvertPixels(width, height, bufferFormat, bufferType, pixels, 0, opaque);

	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(
			GL_TEXTURE_2D,
			0,						// mipmap level
			GL_RGBA8,				// format in OpenGL
			width,					// width in pixels
			height,					// height in pixels
			0,						// border
			GL_RGBA,				// what my format is
			GL_UNSIGNED_BYTE,		// size of each r,g,b
			rgba);					// pointer to the actual texture pixels
	CHECK_GL_ERROR();

	return textureName;
}

void Render_UpdateTexture(
		GLuint textureName,
		int x,
		int y,
		int width,
		int height,
		GLenum bufferFormat,
		GLenum bufferType,
		const GLvoid* pixels,
		int rowBytesInInput)
{
	Render_BindTexture(textureName);

	// rowBytesInInput is a GL_UNPACK_ROW_LENGTH value (in pixels), not a byte count
	const GLvoid* rgba = ConvertPixels(width, height, bufferFormat, bufferType, pixels,
										rowBytesInInput > 0 ? rowBytesInInput : 0,
										IsTextureOpaque(textureName));

	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexSubImage2D(
			GL_TEXTURE_2D,
			0,
			x,
			y,
			width,
			height,
			GL_RGBA,
			GL_UNSIGNED_BYTE,
			rgba);
	CHECK_GL_ERROR();
}

void Render_Load3DMFTextures(TQ3MetaFile* metaFile, GLuint* outTextureNames, bool forceClampUVs)
{
	for (int i = 0; i < metaFile->numTextures; i++)
	{
		TQ3TextureShader* textureShader = &metaFile->textures[i];

		GAME_ASSERT(textureShader->pixmap);

		TQ3TexturingMode meshTexturingMode = kQ3TexturingModeOff;
		GLenum internalFormat;
		GLenum format;
		GLenum type;
		switch (textureShader->pixmap->pixelType)
		{
			case kQ3PixelTypeRGB32:
				meshTexturingMode = kQ3TexturingModeOpaque;
				internalFormat = GL_RGB;
				format = GL_BGRA;
				type = GL_UNSIGNED_INT_8_8_8_8_REV;
				break;
			case kQ3PixelTypeARGB32:
				meshTexturingMode = kQ3TexturingModeAlphaBlend;
				internalFormat = GL_RGBA;
				format = GL_BGRA;
				type = GL_UNSIGNED_INT_8_8_8_8_REV;
				break;
			case kQ3PixelTypeRGB16:
				meshTexturingMode = kQ3TexturingModeOpaque;
				internalFormat = GL_RGB;
				format = GL_BGRA;
				type = GL_UNSIGNED_SHORT_1_5_5_5_REV;
				break;
			case kQ3PixelTypeARGB16:
				meshTexturingMode = kQ3TexturingModeAlphaTest;
				internalFormat = GL_RGBA;
				format = GL_BGRA;
				type = GL_UNSIGNED_SHORT_1_5_5_5_REV;
				break;
			case kQ3PixelTypeRGB24:
				meshTexturingMode = kQ3TexturingModeOpaque;
				internalFormat = GL_RGB;
				format = GL_BGR;
				type = GL_UNSIGNED_BYTE;
				break;
			default:
				DoAlert("3DMF texture: Unsupported kQ3PixelType");
				continue;
		}

		int clampFlags = forceClampUVs ? kRendererTextureFlags_ClampBoth : 0;
		if (textureShader->boundaryU == kQ3ShaderUVBoundaryClamp)
			clampFlags |= kRendererTextureFlags_ClampU;
		if (textureShader->boundaryV == kQ3ShaderUVBoundaryClamp)
			clampFlags |= kRendererTextureFlags_ClampV;

		// Pixmap rows may be padded
		int bpp = RenderMath_BytesPerPixel(RenderMath_ClassifyPixelFormat(format, type));
		GAME_ASSERT(bpp > 0);
		GAME_ASSERT(textureShader->pixmap->rowBytes % bpp == 0);
		int rowLength = textureShader->pixmap->rowBytes / bpp;

		outTextureNames[i] = Render_LoadTexture(
					 internalFormat,						// format in OpenGL
					 textureShader->pixmap->width,			// width in pixels
					 textureShader->pixmap->height,			// height in pixels
					 format,								// what my format is
					 type,									// size of each r,g,b
					 NULL,									// upload below (pixmap rows may be padded)
					 clampFlags);

		Render_UpdateTexture(
					outTextureNames[i],
					0,
					0,
					textureShader->pixmap->width,
					textureShader->pixmap->height,
					format,
					type,
					textureShader->pixmap->image,
					rowLength == (int) textureShader->pixmap->width ? 0 : rowLength);

		// Set glTextureName on meshes
		for (int j = 0; j < metaFile->numMeshes; j++)
		{
			if (metaFile->meshes[j]->internalTextureID == i)
			{
				metaFile->meshes[j]->glTextureName = outTextureNames[i];
				metaFile->meshes[j]->texturingMode = meshTexturingMode;
			}
		}
	}
}

#pragma mark -

/****************************/
/*    FRAME                 */
/****************************/

void Render_StartFrame(void)
{
	bool didMakeCurrent = MakeContextCurrent();
	GAME_ASSERT_MESSAGE(didMakeCurrent, SDL_GetError());

	// Clear rendering statistics
	SDL_memset(&gRenderStats, 0, sizeof(gRenderStats));

	// Clear mesh queue
	gMeshQueueSize = 0;

	// Clear color & depth buffers.
	SetDepthMask(true);			// The depth mask must be re-enabled so we can clear the depth buffer.
	SetColorMask(GL_TRUE);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	GAME_ASSERT(gState.currentTransform == NULL);

	GAME_ASSERT(!gFrameStarted);
	gFrameStarted = true;
}

void Render_SetViewport(int x, int y, int w, int h)
{
	glViewport(x, y, w, h);
}

void Render_FlushQueue(void)
{
	GAME_ASSERT(gFrameStarted);

	// Nothing to draw?
	if (gMeshQueueSize == 0)
		return;

	//--------------------------------------------------------------
	// SORT DRAW QUEUE ENTRIES
	// Opaque meshes are sorted front-to-back,
	// followed by transparent meshes, sorted back-to-front.
	SDL_qsort(
			gMeshQueuePtrs,
			gMeshQueueSize,
			sizeof(gMeshQueuePtrs[0]),
			DrawOrderComparator
	);

	//--------------------------------------------------------------
	// PASS 1: OPAQUE COLOR + DEPTH
	// - Draw opaque meshes (pre-sorted front-to-back) to color AND depth buffers.
	// - Draw transparent meshes (pre-sorted back-to-front after opaque meshes) to depth buffer only.

	int numDeferredColorMeshes = 0;

	SetDepthFunc(GL_LESS);
	SetBlend(false);

	for (int i = 0; i < gMeshQueueSize; i++)
	{
		MeshQueueEntry* entry = gMeshQueuePtrs[i];

		if (!entry->meshIsTransparent)
		{
			// If the mesh is opaque, draw it now
			ReserveStreamRoomForMesh(entry->mesh);
			BeginShadingPass(entry);
			PrepareOpaqueShading(entry);
			SendGeometry(entry);
		}
		else
		{
			// The mesh is transparent -- defer its color pass
			GAME_ASSERT(numDeferredColorMeshes <= i);
			gMeshQueuePtrs[numDeferredColorMeshes++] = entry;		// shoot back to start of queue for next pass

			// If a transparent mesh wants to write to the Z-buffer, do it now
			if (!(entry->mods->statusBits & STATUS_BIT_NOZWRITE))
			{
				ReserveStreamRoomForMesh(entry->mesh);
				BeginDepthPass(entry);
				SendGeometry(entry);
			}
		}
	}

	//--------------------------------------------------------------
	// PASS 2: ALPHA-BLENDED COLOR
	// - Draw transparent meshes to color buffer only

	gRenderStats.meshesPass2 += numDeferredColorMeshes;

	if (numDeferredColorMeshes > 0)
	{
		SetBlend(true);
		SetDepthMask(false);		// don't write to z buffer
		SetDepthFunc(GL_LEQUAL);	// LEQUAL: our meshes' depth info is already in the z buffer (written in pass 1)

		for (int i = 0; i < numDeferredColorMeshes; i++)
		{
			const MeshQueueEntry* entry = gMeshQueuePtrs[i];
			ReserveStreamRoomForMesh(entry->mesh);
			BeginShadingPass(entry);
			PrepareAlphaShading(entry);
			SendGeometry(entry);
		}
	}

	//--------------------------------------------------------------
	// CLEAN UP

	// Clear mesh draw queue
	gMeshQueueSize = 0;

	// Clear transform
	if (NULL != gState.currentTransform)
	{
		SetCurrentModelView(gViewMatrix);
		gState.currentTransform = NULL;
	}
}

void Render_EndFrame(void)
{
	GAME_ASSERT(gFrameStarted);

	Render_FlushQueue();

	gFrameStarted = false;
}

#pragma mark -

static inline float WorldPointToDepth(const TQ3Point3D p)
{
	// This is a simplification of:
	//
	//     Q3Point3D_Transform(&p, &gCameraWorldToFrustumMatrix, &p);
	//     return p.z;
	//
	// This is enough to give us an idea of the depth of a point relative to another.

#define M(x,y) gCameraWorldToFrustumMatrix.value[x][y]
	return p.x*M(0,2) + p.y*M(1,2) + p.z*M(2,2);
#undef M
}

static float GetDepth(
		int						numMeshes,
		TQ3TriMeshData**		meshList,
		const TQ3Point3D*		centerCoord)
{
	if (centerCoord)
	{
		return WorldPointToDepth(*centerCoord);
	}
	else
	{
		// Average centers of all bounding boxes
		float mult = (float) numMeshes / 2.0f;
		TQ3Point3D center = (TQ3Point3D) { 0, 0, 0 };
		for (int i = 0; i < numMeshes; i++)
		{
			center.x += (meshList[i]->bBox.min.x + meshList[i]->bBox.max.x) * mult;
			center.y += (meshList[i]->bBox.min.y + meshList[i]->bBox.max.y) * mult;
			center.z += (meshList[i]->bBox.min.z + meshList[i]->bBox.max.z) * mult;
		}
		return WorldPointToDepth(center);
	}
}

static bool IsMeshTransparent(const TQ3TriMeshData* mesh, const RenderModifiers* mods)
{
	return	mesh->texturingMode == kQ3TexturingModeAlphaBlend
			|| mesh->diffuseColor.a < .999f
			|| mods->diffuseColor.a < .999f
			|| mods->autoFadeFactor < .999f
			|| (mods->statusBits & STATUS_BIT_GLOW)
	;
}

static MeshQueueEntry* NewMeshQueueEntry(void)
{
	MeshQueueEntry* entry = &gMeshQueueEntryPool[gMeshQueueSize];
	gMeshQueuePtrs[gMeshQueueSize] = entry;
	gMeshQueueSize++;
	return entry;
}

void Render_SubmitMeshList(
		int						numMeshes,
		TQ3TriMeshData**		meshList,
		const TQ3Matrix4x4*		transform,
		const RenderModifiers*	mods,
		const TQ3Point3D*		centerCoord)
{
	if (numMeshes <= 0)
		SDL_Log("not drawing this!\n");

	GAME_ASSERT(gFrameStarted);
	GAME_ASSERT(gMeshQueueSize + numMeshes <= MESHQUEUE_MAX_SIZE);

	float depth = GetDepth(numMeshes, meshList, centerCoord);

	for (int i = 0; i < numMeshes; i++)
	{
		MeshQueueEntry* entry = NewMeshQueueEntry();
		entry->mesh				= meshList[i];
		entry->transform		= transform;
		entry->mods				= mods ? mods : &kDefaultRenderMods;
		entry->depth			= depth;
		entry->meshIsTransparent= IsMeshTransparent(entry->mesh, entry->mods);

		gRenderStats.meshesPass1++;
		gRenderStats.triangles += entry->mesh->numTriangles;

		GAME_ASSERT(!(entry->mods->statusBits & STATUS_BIT_HIDDEN));
	}
}

void Render_SubmitMesh(
		const TQ3TriMeshData*	mesh,
		const TQ3Matrix4x4*		transform,
		const RenderModifiers*	mods,
		const TQ3Point3D*		centerCoord)
{
	GAME_ASSERT(gFrameStarted);
	GAME_ASSERT(gMeshQueueSize < MESHQUEUE_MAX_SIZE);

	MeshQueueEntry* entry = NewMeshQueueEntry();
	entry->mesh				= mesh;
	entry->transform		= transform;
	entry->mods				= mods ? mods : &kDefaultRenderMods;
	entry->depth			= GetDepth(1, (TQ3TriMeshData **) &mesh, centerCoord);
	entry->meshIsTransparent= IsMeshTransparent(entry->mesh, entry->mods);

	gRenderStats.meshesPass1++;
	gRenderStats.triangles += entry->mesh->numTriangles;

	GAME_ASSERT(!(entry->mods->statusBits & STATUS_BIT_HIDDEN));
}

#pragma mark -

static int DrawOrderComparator(const void* a_void, const void* b_void)
{
	static const int AFirst		= -1;
	static const int BFirst		= +1;
	static const int DontCare	= 0;

	const MeshQueueEntry* a = *(MeshQueueEntry**) a_void;
	const MeshQueueEntry* b = *(MeshQueueEntry**) b_void;

	// First check manual priority

	if (a->mods->drawOrder < b->mods->drawOrder)
		return AFirst;

	if (a->mods->drawOrder > b->mods->drawOrder)
		return BFirst;

	// A and B have the same manual priority
	// Compare their transparencies (opaque meshes go first)

	if (a->meshIsTransparent != b->meshIsTransparent)
	{
		return b->meshIsTransparent? AFirst: BFirst;
	}

	// A and B have the same manual priority AND transparency
	// Compare their depths

	if (!a->meshIsTransparent)					// both A and B are OPAQUE meshes: order them front-to-back
	{
		if (a->depth < b->depth)				// A is closer to the camera, draw it first
			return AFirst;

		if (a->depth > b->depth)				// B is closer to the camera, draw it first
			return BFirst;
	}
	else										// both A and B are TRANSPARENT meshes: order them back-to-front
	{
		if (a->depth < b->depth)				// A is closer to the camera, draw it last
			return BFirst;

		if (a->depth > b->depth)				// B is closer to the camera, draw it last
			return AFirst;
	}

	return DontCare;
}

#pragma mark -

/****************************/
/*    GEOMETRY STREAMING    */
/****************************/

static inline size_t AlignUp(size_t n)
{
	return (n + (STREAM_ALIGNMENT - 1)) & ~(size_t)(STREAM_ALIGNMENT - 1);
}

// Makes sure the next `bytes` (already aligned) fit in a streaming buffer, orphaning it
// (and growing it if needed) if they don't.
static void EnsureStreamRoom(GLenum target, size_t* capacity, size_t* offset, size_t bytes)
{
	if (*offset + bytes <= *capacity)
		return;

	while (*capacity < bytes)
		*capacity *= 2;
	glBufferData(target, (GLsizeiptr) *capacity, NULL, GL_STREAM_DRAW);		// orphan
	*offset = 0;
}

// Reserves space for `bytes` in a streaming buffer, orphaning it if it's full.
// Returns the byte offset to write to.
static size_t ReserveStream(GLenum target, size_t* capacity, size_t* offset, size_t bytes)
{
	size_t aligned = AlignUp(bytes);
	EnsureStreamRoom(target, capacity, offset, aligned);

	size_t at = *offset;
	*offset += aligned;
	return at;
}

// A mesh streams up to four vertex attributes, one BindAttribArray at a time. Orphaning
// the vertex buffer between two of them would lose the ones already sent, since attribute
// pointers name the buffer object, not its old storage. So reserve room for all of them
// before the first one goes out.
static void ReserveStreamRoomForMesh(const TQ3TriMeshData* mesh)
{
	size_t n = (size_t) mesh->numPoints;
	size_t worstCase =
			AlignUp(sizeof(TQ3Point3D) * n)			// positions
			+ AlignUp(sizeof(TQ3Param2D) * n)		// UVs
			+ AlignUp(sizeof(TQ3Vector3D) * n)		// normals
			+ AlignUp(sizeof(TQ3ColorRGBA) * n);	// vertex colors
	EnsureStreamRoom(GL_ARRAY_BUFFER, &gStreamVBOCapacity, &gStreamVBOOffset, worstCase);
}

static size_t StreamVertexData(const void* data, size_t bytes)
{
	size_t at = ReserveStream(GL_ARRAY_BUFFER, &gStreamVBOCapacity, &gStreamVBOOffset, bytes);
	glBufferSubData(GL_ARRAY_BUFFER, (GLintptr) at, (GLsizeiptr) bytes, data);
	return at;
}

static size_t StreamIndexData(const void* data, size_t bytes)
{
	size_t at = ReserveStream(GL_ELEMENT_ARRAY_BUFFER, &gStreamIBOCapacity, &gStreamIBOOffset, bytes);
	glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, (GLintptr) at, (GLsizeiptr) bytes, data);
	return at;
}

static inline void SetAttribEnabled(int attrib, bool enable)
{
	if (gAttribEnabled[attrib] != enable)
	{
		if (enable)
			glEnableVertexAttribArray(attrib);
		else
			glDisableVertexAttribArray(attrib);
		gAttribEnabled[attrib] = enable;
	}
}

static void BindAttribArray(int attrib, int numComponents, const void* data, size_t bytes)
{
	size_t offset = StreamVertexData(data, bytes);
	SetAttribEnabled(attrib, true);
	glVertexAttribPointer(attrib, numComponents, GL_FLOAT, GL_FALSE, 0, (const void*)(uintptr_t) offset);
}

#pragma mark -

/****************************/
/*    UNIFORM UPLOAD        */
/****************************/

static inline bool Color4Equal(const float* a, const float* b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

static void FlushShading(void)
{
	int which = gShading.alphaTest ? kShader_AlphaTest : kShader_Opaque;
	ShaderProgram* sp = &gShaders[which];

	if (gBoundShader != which)
	{
		glUseProgram(sp->program);
		gBoundShader = which;
	}

	if (sp->projectionGen != gProjectionGen)
	{
		glUniformMatrix4fv(sp->uProjection, 1, GL_FALSE, gProjection);
		sp->projectionGen = gProjectionGen;
	}

	if (sp->modelViewGen != gModelViewGen)
	{
		glUniformMatrix4fv(sp->uModelView, 1, GL_FALSE, gModelView);
		sp->modelViewGen = gModelViewGen;
	}

	if (gShading.lighting)
	{
		if (gNormalMatrixGen != gModelViewGen)
		{
			RenderMath_NormalMatrix(gModelView, gNormalMatrix);
			gNormalMatrixGen = gModelViewGen;
		}

		if (sp->normalMatrixGen != gNormalMatrixGen)
		{
			glUniformMatrix3fv(sp->uNormalMatrix, 1, GL_FALSE, gNormalMatrix);
			sp->normalMatrixGen = gNormalMatrixGen;
		}

		if (sp->lightsGen != gLightsGen)
		{
			glUniform3fv(sp->uSceneAmbient, 1, gSceneAmbient);
			glUniform1i(sp->uNumLights, gNumFillLights);
			glUniform3fv(sp->uLightDirEye, MAX_FILL_LIGHTS, &gLightDirEye[0][0]);
			glUniform3fv(sp->uLightDiffuse, MAX_FILL_LIGHTS, &gLightDiffuse[0][0]);
			sp->lightsGen = gLightsGen;
		}
	}

	if (gShading.fog && sp->fogGen != gFogGen)
	{
		float range = gFogEnd - gFogStart;
		glUniform2f(sp->uFogRange, gFogStart, range != 0 ? 1.0f / range : 0.0f);
		glUniform3fv(sp->uFogColor, 1, gFogColor);
		sp->fogGen = gFogGen;
	}

	if (sp->lighting != gShading.lighting)
	{
		glUniform1i(sp->uLighting, gShading.lighting);
		sp->lighting = gShading.lighting;
	}

	if (sp->useVertexColor != gShading.useVertexColor)
	{
		glUniform1i(sp->uUseVertexColor, gShading.useVertexColor);
		sp->useVertexColor = gShading.useVertexColor;
	}

	if (sp->textured != gShading.textured)
	{
		glUniform1i(sp->uTextured, gShading.textured);
		sp->textured = gShading.textured;
	}

	if (sp->fog != gShading.fog)
	{
		glUniform1i(sp->uFog, gShading.fog);
		sp->fog = gShading.fog;
	}

	if (gShading.useVertexColor)
	{
		if (!Color4Equal(sp->vertexColorMultiplier, gShading.vertexColorMultiplier))
		{
			glUniform4fv(sp->uVertexColorMultiplier, 1, gShading.vertexColorMultiplier);
			SDL_memcpy(sp->vertexColorMultiplier, gShading.vertexColorMultiplier, sizeof(float[4]));
		}
	}
	else
	{
		if (!Color4Equal(sp->currentColor, gShading.currentColor))
		{
			glUniform4fv(sp->uCurrentColor, 1, gShading.currentColor);
			SDL_memcpy(sp->currentColor, gShading.currentColor, sizeof(float[4]));
		}
	}
}

#pragma mark -

/****************************/
/*    DRAWING               */
/****************************/

static void SendGeometry(const MeshQueueEntry* entry)
{
	uint32_t statusBits = entry->mods->statusBits;

	const TQ3TriMeshData* mesh = entry->mesh;

	// Cull backfaces or not
	SetCullFace(!(statusBits & STATUS_BIT_KEEPBACKFACES));

	// To keep backfaces on a transparent mesh, draw backfaces first, then frontfaces.
	// This enhances the appearance of e.g. translucent spheres,
	// without the need to depth-sort individual faces.
	if (statusBits & STATUS_BIT_KEEPBACKFACES_2PASS)
		SetCullFaceMode(GL_FRONT);		// Pass 1: draw backfaces (cull frontfaces)

	// Submit transformation matrix if any
	if (gState.currentTransform != entry->transform)
	{
		if (entry->transform)
		{
			// QD3D row-vector order: object -> world -> view
			TQ3Matrix4x4 view;
			TQ3Matrix4x4 mv;
			SDL_memcpy(&view.value[0][0], gViewMatrix, sizeof(gViewMatrix));
			Q3Matrix4x4_Multiply(entry->transform, &view, &mv);
			SetCurrentModelView(&mv.value[0][0]);
		}
		else
		{
			SetCurrentModelView(gViewMatrix);
		}

		gState.currentTransform = entry->transform;
	}

	FlushShading();

	// Submit vertex data
	BindAttribArray(kAttrib_Position, 3, mesh->points, sizeof(TQ3Point3D) * mesh->numPoints);

	size_t indexOffset = StreamIndexData(mesh->triangles, sizeof(TQ3TriMeshTriangleData) * mesh->numTriangles);

	// Draw the mesh
	glDrawElements(GL_TRIANGLES, mesh->numTriangles*3, GL_UNSIGNED_INT, (const void*)(uintptr_t) indexOffset);
	CHECK_GL_ERROR();

	// Pass 2 to draw transparent meshes without face culling (see above for an explanation)
	if (statusBits & STATUS_BIT_KEEPBACKFACES_2PASS)
	{
		// Restored glCullFace to GL_BACK, which is the default for all other meshes.
		SetCullFaceMode(GL_BACK);	// pass 2: draw frontfaces (cull backfaces)

		// Draw the mesh again
		glDrawElements(GL_TRIANGLES, mesh->numTriangles * 3, GL_UNSIGNED_INT, (const void*)(uintptr_t) indexOffset);
		CHECK_GL_ERROR();
	}
}

static bool MeshWantsTexture(const TQ3TriMeshData* mesh)
{
	return gDebugMode != DEBUG_MODE_NOTEXTURES
		&& (mesh->texturingMode & kQ3TexturingModeExt_OpacityModeMask) != kQ3TexturingModeOff;
}

static void BeginDepthPass(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	uint32_t statusBits = entry->mods->statusBits;

	GAME_ASSERT(!(statusBits & STATUS_BIT_NOZWRITE));		// assume nozwrite objects were filtered out

	// Never write to color buffer in this pass
	SetColorMask(GL_FALSE);

	// Always write to depth buffer in this pass
	SetDepthMask(true);

	SetColor4f(gShading.currentColor, 1, 1, 1, 1);
	gShading.useVertexColor = 0;
	gShading.lighting = 0;
	gShading.fog = 0;
	SetAttribEnabled(kAttrib_Color, false);
	SetAttribEnabled(kAttrib_Normal, false);

	// Texture mapping
	if (MeshWantsTexture(mesh))
	{
		GAME_ASSERT(mesh->vertexUVs);

		gShading.alphaTest = true;
		gShading.textured = 1;
		Render_BindTexture(mesh->glTextureName);
		BindAttribArray(kAttrib_TexCoord, 2, mesh->vertexUVs, sizeof(TQ3Param2D) * mesh->numPoints);
	}
	else
	{
		gShading.alphaTest = false;
		gShading.textured = 0;
		SetAttribEnabled(kAttrib_TexCoord, false);
	}
}

static void BeginShadingPass(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	uint32_t statusBits = entry->mods->statusBits;

	// Always write to color mask in this pass
	SetColorMask(GL_TRUE);

	// Environment map effect
	if (statusBits & STATUS_BIT_REFLECTIONMAP)
		EnvironmentMapTriMesh(mesh, entry->transform);

	// Apply gouraud or null illumination
	gShading.lighting =
			!( (statusBits & STATUS_BIT_NULLSHADER) || (mesh->texturingMode & kQ3TexturingModeExt_NullShaderFlag) );

	// Apply fog or not
	gShading.fog = gState.sceneHasFog && !(statusBits & STATUS_BIT_NOFOG);

	// Texture mapping
	if (MeshWantsTexture(mesh))
	{
		gShading.textured = 1;
		Render_BindTexture(mesh->glTextureName);
		const TQ3Param2D* uvs = (statusBits & STATUS_BIT_REFLECTIONMAP) ? gEnvMapUVs : mesh->vertexUVs;
		BindAttribArray(kAttrib_TexCoord, 2, uvs, sizeof(TQ3Param2D) * mesh->numPoints);
	}
	else
	{
		gShading.textured = 0;
		SetAttribEnabled(kAttrib_TexCoord, false);
	}

	// Submit normal data if any
	if (mesh->hasVertexNormals && !(statusBits & STATUS_BIT_NULLSHADER))
	{
		BindAttribArray(kAttrib_Normal, 3, mesh->vertexNormals, sizeof(TQ3Vector3D) * mesh->numPoints);
	}
	else
	{
		SetAttribEnabled(kAttrib_Normal, false);
	}
}

static void PrepareOpaqueShading(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	const uint32_t statusBits = entry->mods->statusBits;

	TQ3TexturingMode texturingMode = (mesh->texturingMode & kQ3TexturingModeExt_OpacityModeMask);

	// Write to z-buffer
	SetDepthMask(!(statusBits & STATUS_BIT_NOZWRITE));

	// Enable alpha testing if the mesh's texture calls for it
	gShading.alphaTest = texturingMode == kQ3TexturingModeAlphaTest;

	// Per-vertex colors
	if (mesh->hasVertexColors)
	{
		gShading.useVertexColor = 1;
		SetColor4f(gShading.vertexColorMultiplier, 1, 1, 1, 1);
		BindAttribArray(kAttrib_Color, 4, mesh->vertexColors, sizeof(TQ3ColorRGBA) * mesh->numPoints);
	}
	else
	{
		gShading.useVertexColor = 0;
		SetAttribEnabled(kAttrib_Color, false);

		// Apply diffuse color for the entire mesh
		SetColor4f(gShading.currentColor,
				mesh->diffuseColor.r * entry->mods->diffuseColor.r,
				mesh->diffuseColor.g * entry->mods->diffuseColor.g,
				mesh->diffuseColor.b * entry->mods->diffuseColor.b,
				1.0f);
	}
}

static void PrepareAlphaShading(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	const uint32_t statusBits = entry->mods->statusBits;

	// No alpha testing in the blended pass
	gShading.alphaTest = false;

	// Set additive alpha blending or not
	SetBlendAdditive(!!(statusBits & STATUS_BIT_GLOW));

	// Per-vertex colors
	if (mesh->hasVertexColors)
	{
		// The fixed-function pipeline ignores the diffuse color when per-vertex colors are
		// sent, so only the auto-fade factor applies to the vertex alpha.
		gShading.useVertexColor = 1;
		SetColor4f(gShading.vertexColorMultiplier, 1, 1, 1, entry->mods->autoFadeFactor);
		BindAttribArray(kAttrib_Color, 4, mesh->vertexColors, sizeof(TQ3ColorRGBA) * mesh->numPoints);
	}
	else
	{
		gShading.useVertexColor = 0;
		SetAttribEnabled(kAttrib_Color, false);

		// Apply diffuse color for the entire mesh
		SetColor4f(gShading.currentColor,
				mesh->diffuseColor.r * entry->mods->diffuseColor.r,
				mesh->diffuseColor.g * entry->mods->diffuseColor.g,
				mesh->diffuseColor.b * entry->mods->diffuseColor.b,
				mesh->diffuseColor.a * entry->mods->diffuseColor.a * entry->mods->autoFadeFactor);
	}
}

void Render_ResetColor(void)
{
	SetBlend(false);
	gShading.alphaTest = false;
	gShading.lighting = 0;
	gShading.textured = 0;
	gShading.fog = 0;
	gShading.useVertexColor = 0;
	SetColor4f(gShading.currentColor, 1, 1, 1, 1);
	SetAttribEnabled(kAttrib_Normal, false);
	SetAttribEnabled(kAttrib_Color, false);
	SetAttribEnabled(kAttrib_TexCoord, false);
}

#pragma mark -

/****************************/
/*    DEBUG LINES           */
/****************************/

void Render_DebugLinesBegin(GLenum mode)
{
	GAME_ASSERT(mode == GL_LINES || mode == GL_LINE_STRIP);
	gDebugLinesMode = mode;
	gDebugLinesCount = 0;
}

void Render_DebugLinesVertex(float x, float y, float z)
{
	if (gDebugLinesCount >= DEBUG_LINES_MAX_VERTICES)
		return;
	float* v = &gDebugLinesBuffer[gDebugLinesCount * 3];
	v[0] = x;
	v[1] = y;
	v[2] = z;
	gDebugLinesCount++;
}

void Render_DebugLinesEnd(void)
{
	if (gDebugLinesCount < 2)
		return;

	ForgetCurrentTransform();

	SetColorMask(GL_TRUE);
	SetCullFace(false);
	gShading.alphaTest = false;
	gShading.lighting = 0;
	gShading.textured = 0;
	gShading.fog = 0;
	gShading.useVertexColor = 0;
	SetAttribEnabled(kAttrib_Normal, false);
	SetAttribEnabled(kAttrib_Color, false);
	SetAttribEnabled(kAttrib_TexCoord, false);

	FlushShading();
	BindAttribArray(kAttrib_Position, 3, gDebugLinesBuffer, sizeof(float) * 3 * gDebugLinesCount);
	glDrawArrays(gDebugLinesMode, 0, gDebugLinesCount);
	CHECK_GL_ERROR();

	gDebugLinesCount = 0;
}

void Render_SetWireframe(bool wireframe)
{
#if !BUGDOM_GLES3
	glPolygonMode(GL_FRONT_AND_BACK, wireframe ? GL_LINE : GL_FILL);
#else
	(void) wireframe;
#endif
}

#pragma mark -

//=======================================================================================================

TQ3Vector2D FitRectKeepAR(
	int logicalWidth,
	int logicalHeight,
	float displayWidth,
	float displayHeight)
{
	float displayAR = (float)displayWidth / (float)displayHeight;
	float logicalAR = (float)logicalWidth / (float)logicalHeight;

	if (displayAR >= logicalAR)
	{
		return (TQ3Vector2D) { displayHeight * logicalAR, displayHeight };
	}
	else
	{
		return (TQ3Vector2D) { displayWidth, displayWidth / logicalAR };
	}
}

/****************************/
/*    2D    */
/****************************/

void Render_Enter2D_Full640x480(void)
{
	if (gGamePrefs.force4x3AspectRatio)
	{
		TQ3Vector2D fitted = FitRectKeepAR(GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT, gWindowWidth, gWindowHeight);
		glViewport(
			(GLint) (0.5f * (gWindowWidth - fitted.x)),
			(GLint) (0.5f * (gWindowHeight - fitted.y)),
			(GLint) ceilf(fitted.x),
			(GLint) ceilf(fitted.y));
	}
	else
	{
		glViewport(0, 0, gWindowWidth, gWindowHeight);
	}

	LoadOrtho(0, 640, 480, 0, 0, 1000);
}

void Render_Enter2D_NormalizedCoordinates(float aspect)
{
	LoadOrtho(-aspect, aspect, -1, 1, 0, 1000);
}

void Render_Enter2D_NativeResolution(void)
{
	LoadOrtho(0, gWindowWidth, gWindowHeight, 0, 0, 1000);
}

void Render_Enter2D_Custom(float left, float right, float bottom, float top)
{
	LoadOrtho(left, right, bottom, top, 0, 1000);
}

void Render_Exit2D(void)
{
	PopMatrices();
}

#pragma mark -

//=======================================================================================================

/*******************************************/
/*    BACKDROP/OVERLAY (COVER WINDOW)      */
/*******************************************/

void Render_DrawFadeOverlay(float opacity)
{
	GAME_ASSERT(gFullscreenQuad);

	gFullscreenQuad->texturingMode = kQ3TexturingModeOff;
	gFullscreenQuad->diffuseColor = (TQ3ColorRGBA) { 0,0,0,1.0f-opacity };

	Render_SubmitMesh(gFullscreenQuad, NULL, &kDefaultRenderMods_FadeOverlay, &kQ3Point3D_Zero);
}

#pragma mark -

TQ3Area Render_GetAdjustedViewportRect(Rect paneClip, int logicalWidth, int logicalHeight)
{
	float scaleX;
	float scaleY;
	float xoff = 0;
	float yoff = 0;

	if (!gGamePrefs.force4x3AspectRatio)
	{
		scaleX = gWindowWidth / (float)logicalWidth;	// scale clip pane to window size
		scaleY = gWindowHeight / (float)logicalHeight;
	}
	else
	{
		TQ3Vector2D fitted = FitRectKeepAR(logicalWidth, logicalHeight, gWindowWidth, gWindowHeight);
		xoff = (gWindowWidth - fitted.x) * 0.5f;
		yoff = (gWindowHeight - fitted.y) * 0.5f;
		scaleX = fitted.x / (float)logicalWidth;
		scaleY = fitted.y / (float)logicalHeight;
	}

	float left   = xoff + scaleX * paneClip.left;
	float right  = xoff + scaleX * (logicalWidth - paneClip.right);
	float top    = yoff + scaleY * paneClip.top;
	float bottom = yoff + scaleY * (logicalHeight - paneClip.bottom);

	// Floor min to avoid seam at edges of HUD if scale ratio is dirty
	left = floorf(left);
	top = floorf(top);
	// Ceil max to avoid seam at edges of HUD if scale ratio is dirty
	right = ceilf(right);
	bottom = ceilf(bottom);

	return (TQ3Area) {{left,top},{right,bottom}};
}
