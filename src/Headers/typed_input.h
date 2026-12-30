//
// typed_input.h
// Keyboard input for text entry (the high-score name), in the order it was typed.
//
// While text input is on, typed text and the keyboard's editing keys go into one
// queue, so a reader applies a Backspace or Return only after every character typed
// before it, even when both arrive in the same event pump. Free of game state so
// Tests/TypedInputTests.c can drive it with synthetic events.
//

#pragma once

#include <SDL3/SDL.h>

			/* ASCII */

#define	CHAR_RETURN			0x0d	/* ASCII code for Return key */
#define CHAR_UP				0x1e
#define CHAR_DOWN			0x1f
#define	CHAR_LEFT			0x1c
#define	CHAR_RIGHT			0x1d
#define	CHAR_DELETE			0x08
#define CHAR_FORWARD_DELETE	0x7f

#ifdef __cplusplus
extern "C" {
#endif

// Starts or stops queueing, with an empty queue either way. Nothing is queued while
// stopped, so keys pressed on other screens never reach a later name entry.
void TypedInput_Start(void);
void TypedInput_Stop(void);

// Queues the printable ASCII characters of an SDL_EVENT_TEXT_INPUT string, in order.
// Other characters are skipped without losing the ones after them.
void TypedInput_QueueText(const char* utf8);

// Queues the editing key of an SDL_EVENT_KEY_DOWN (repeats included): Backspace, Delete,
// the arrows and Return become the CHAR_ codes above. Other keys, and any key with Alt
// or Cmd/Win held (Alt+Return toggles fullscreen), are ignored.
void TypedInput_QueueKey(SDL_Scancode scancode, SDL_Keymod mod);

// Next printable ASCII character or CHAR_ editing code, in typed order; '\0' when empty.
char TypedInput_Pop(void);

#ifdef __cplusplus
}
#endif
