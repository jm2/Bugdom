//
// TypedInputTests.c
// Unit tests for TypedInput.c: typed text and the keyboard's editing keys come out
// in the order they were typed, even when they arrive in the same event pump, and
// nothing is queued while name entry is not running.
//

#include "typed_input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)																\
	do {																		\
		if (!(cond)) {															\
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
			exit(1);															\
		}																		\
	} while (0)

// Pops everything queued into a string.
static const char* Drain(void)
{
	static char buf[128];
	int n = 0;
	for (char c = TypedInput_Pop(); c; c = TypedInput_Pop())
	{
		CHECK(n < (int) sizeof(buf) - 1);
		buf[n++] = c;
	}
	buf[n] = '\0';
	return buf;
}

static void TestTextThenBackspace(void)
{
	// "BC" committed in one text event, then Backspace in the same pump
	TypedInput_Start();
	TypedInput_QueueText("BC");
	TypedInput_QueueKey(SDL_SCANCODE_BACKSPACE, SDL_KMOD_NONE);
	CHECK(0 == strcmp(Drain(), "BC\x08"));
	TypedInput_Stop();
}

static void TestBackspaceThenText(void)
{
	// Backspace pressed before "C" in the same pump: the delete comes first
	TypedInput_Start();
	TypedInput_QueueKey(SDL_SCANCODE_BACKSPACE, SDL_KMOD_NONE);
	TypedInput_QueueText("C");
	CHECK(0 == strcmp(Drain(), "\x08" "C"));
	TypedInput_Stop();
}

static void TestTextBeforeReturn(void)
{
	TypedInput_Start();
	TypedInput_QueueText("SAM");
	TypedInput_QueueKey(SDL_SCANCODE_RETURN, SDL_KMOD_NONE);
	TypedInput_QueueText("X");
	CHECK(0 == strcmp(Drain(), "SAM\x0d" "X"));
	TypedInput_Stop();
}

static void TestEditingKeys(void)
{
	TypedInput_Start();
	TypedInput_QueueKey(SDL_SCANCODE_LEFT, SDL_KMOD_NONE);
	TypedInput_QueueKey(SDL_SCANCODE_RIGHT, SDL_KMOD_NONE);
	TypedInput_QueueKey(SDL_SCANCODE_UP, SDL_KMOD_NONE);
	TypedInput_QueueKey(SDL_SCANCODE_DOWN, SDL_KMOD_NONE);
	TypedInput_QueueKey(SDL_SCANCODE_DELETE, SDL_KMOD_NONE);
	TypedInput_QueueKey(SDL_SCANCODE_KP_ENTER, SDL_KMOD_NONE);
	const char* got = Drain();
	const char expected[] = { CHAR_LEFT, CHAR_RIGHT, CHAR_UP, CHAR_DOWN, CHAR_FORWARD_DELETE, CHAR_RETURN, '\0' };
	CHECK(0 == strcmp(got, expected));
	TypedInput_Stop();
}

static void TestIgnoredKeys(void)
{
	TypedInput_Start();
	TypedInput_QueueKey(SDL_SCANCODE_A, SDL_KMOD_NONE);				// letters arrive as text
	TypedInput_QueueKey(SDL_SCANCODE_ESCAPE, SDL_KMOD_NONE);
	TypedInput_QueueKey(SDL_SCANCODE_RETURN, SDL_KMOD_LALT);		// Alt+Return toggles fullscreen
	TypedInput_QueueKey(SDL_SCANCODE_BACKSPACE, SDL_KMOD_LGUI);		// Cmd+Backspace
	CHECK(0 == strcmp(Drain(), ""));
	TypedInput_QueueKey(SDL_SCANCODE_BACKSPACE, SDL_KMOD_LSHIFT);	// Shift doesn't stop a key
	CHECK(0 == strcmp(Drain(), "\x08"));
	TypedInput_Stop();
}

static void TestNonAsciiSkipped(void)
{
	TypedInput_Start();
	TypedInput_QueueText("\xc3\xa9" "1\t2\xe2\x82\xac" "3");		// é 1 TAB 2 € 3
	CHECK(0 == strcmp(Drain(), "123"));
	TypedInput_QueueText(NULL);
	CHECK(0 == strcmp(Drain(), ""));
	TypedInput_Stop();
}

static void TestNothingQueuedWhileStopped(void)
{
	TypedInput_Stop();
	TypedInput_QueueText("abc");
	TypedInput_QueueKey(SDL_SCANCODE_BACKSPACE, SDL_KMOD_NONE);
	CHECK(TypedInput_Pop() == '\0');

	// Starting empties anything left from before
	TypedInput_Start();
	TypedInput_QueueText("left over");
	TypedInput_Start();
	CHECK(TypedInput_Pop() == '\0');

	// Stopping empties it too
	TypedInput_QueueText("x");
	TypedInput_Stop();
	TypedInput_Start();
	CHECK(TypedInput_Pop() == '\0');
	TypedInput_Stop();
}

static void TestFullQueueKeepsOldest(void)
{
	char text[101];
	for (int i = 0; i < 100; i++)
		text[i] = (char) ('a' + i % 26);
	text[100] = '\0';

	TypedInput_Start();
	TypedInput_QueueText(text);
	TypedInput_QueueKey(SDL_SCANCODE_RETURN, SDL_KMOD_NONE);		// dropped: the queue is full
	const char* got = Drain();
	CHECK(strlen(got) == 64);
	CHECK(0 == strncmp(got, text, 64));

	// The ring wraps: after draining, new input still comes out in order
	TypedInput_QueueText("xyz");
	TypedInput_QueueKey(SDL_SCANCODE_BACKSPACE, SDL_KMOD_NONE);
	CHECK(0 == strcmp(Drain(), "xyz\x08"));
	TypedInput_Stop();
}

int main(void)
{
	TestTextThenBackspace();
	TestBackspaceThenText();
	TestTextBeforeReturn();
	TestEditingKeys();
	TestIgnoredKeys();
	TestNonAsciiSkipped();
	TestNothingQueuedWhileStopped();
	TestFullQueueKeepsOldest();
	printf("TypedInputTests: all passed\n");
	return 0;
}
