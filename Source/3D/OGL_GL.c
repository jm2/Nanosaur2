//
// OGL_GL.c
// Dynamic OpenGL 3.3 Core entry point loader for desktop platforms that do
// not export post-1.1 entry points directly (Windows, Linux).
//

#define N2_FFP_IMPLEMENTATION 1
#include "ogl_gl.h"

#if N2_USE_GL_LOADER

#define N2_GL_DEFINE_PROC(type, name) type n2_##name = NULL;
N2_GL_PROC_LIST(N2_GL_DEFINE_PROC)
#undef N2_GL_DEFINE_PROC

bool OGL_LoadFunctions(void)
{
	bool ok = true;

#define N2_GL_LOAD_PROC(type, name)                                            \
	do {                                                                       \
		SDL_FunctionPointer proc = SDL_GL_GetProcAddress(#name);              \
		if (!proc) {                                                           \
			SDL_LogError(SDL_LOG_CATEGORY_RENDER,                             \
						 "OGL_LoadFunctions: missing OpenGL symbol %s", #name); \
			ok = false;                                                        \
		}                                                                      \
		n2_##name = (type) proc;                                              \
	} while (0);

	N2_GL_PROC_LIST(N2_GL_LOAD_PROC)
#undef N2_GL_LOAD_PROC

	return ok;
}

#else

bool OGL_LoadFunctions(void)
{
	return true;
}

#endif
