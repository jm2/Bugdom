//
// gl_context_angle.h
// iOS OpenGL ES 3.0 context over ANGLE (Metal backend) with ProMotion
// CADisplayLink pacing, backgrounding safety, and achieved refresh-rate reporting.
//

#pragma once

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Creates the SDL_MetalView, ANGLE Metal EGLDisplay/EGLSurface/EGLContext, and
// starts the ProMotion CADisplayLink pacing thread. Updates *inOutAntialiasingLevel
// if MSAA had to fall back to a lower sample count supported by ANGLE Metal.
bool GLContextANGLE_Create(SDL_Window *window, int *inOutAntialiasingLevel);

// The EGLContext created above (NULL if none), stored as the renderer's opaque context handle.
void *GLContextANGLE_GetContext(void);

// Stops pacing, destroys EGL objects, and destroys the SDL_MetalView.
void GLContextANGLE_Destroy(void);

// Makes the ANGLE EGL context current on the calling thread.
bool GLContextANGLE_MakeCurrent(void);

// Applies swap interval (best-effort on iOS; ProMotion pacing is driven by CADisplayLink).
void GLContextANGLE_SetSwapInterval(int interval);

// Presents the current frame via eglSwapBuffers and waits for the next display-link tick.
void GLContextANGLE_SwapWindow(void);

// Lifecycle hooks called from SDL_EVENT_WILL_ENTER_BACKGROUND / DID_ENTER_FOREGROUND.
// WillEnterBackground drains in-flight GPU work once with glFinish() and pauses
// CADisplayLink so drawing and presentation stop submitting frames while
// backgrounded (see Render_CanDraw).
void GLContextANGLE_WillEnterBackground(void);
void GLContextANGLE_DidEnterForeground(void);
bool GLContextANGLE_IsBackgrounded(void);

// Pins CADisplayLink to a specific target refresh rate for even vsync pacing
// and power savings.
// Pass <= 0 to restore the panel's maximum ProMotion range.
void GLContextANGLE_SetTargetFrameRate(int hz);

// Returns the OS-granted display refresh rate in Hz (e.g. 120 on ProMotion,
// 60 in Low Power Mode / Limit Frame Rate / 60 Hz panels).
int GLContextANGLE_GetRefreshRate(void);

#ifdef __cplusplus
}
#endif
