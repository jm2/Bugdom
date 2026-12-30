// GLSUPPORT.C
// Dynamic OpenGL 3.3 core function loader for desktop platforms that do not
// export post-1.1 entry points directly (Windows, Linux).
// Adapted from Cro-Mag Rally's OGL_GL.c.
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include "gl_support.h"

#if BUGDOM_USE_GL_LOADER

#define BUGDOM_GL_DEFINE_PROC(type, name) type bgl_##name = NULL;
BUGDOM_GL_PROC_LIST(BUGDOM_GL_DEFINE_PROC)
#undef BUGDOM_GL_DEFINE_PROC

bool GL_LoadFunctions(void)
{
	bool ok = true;

#define BUGDOM_GL_LOAD_PROC(type, name)												\
	do {																			\
		SDL_FunctionPointer proc = SDL_GL_GetProcAddress(#name);					\
		if (!proc)																	\
		{																			\
			SDL_LogError(SDL_LOG_CATEGORY_RENDER,									\
						 "GL_LoadFunctions: missing OpenGL symbol %s", #name);		\
			ok = false;																\
		}																			\
		bgl_##name = (type) proc;													\
	} while (0);

	BUGDOM_GL_PROC_LIST(BUGDOM_GL_LOAD_PROC)
#undef BUGDOM_GL_LOAD_PROC

	return ok;
}

#else

bool GL_LoadFunctions(void)
{
	return true;
}

#endif
