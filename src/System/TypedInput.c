// TYPED INPUT.C
// Ordered keyboard input for text entry. See typed_input.h.
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include "typed_input.h"

static char		gQueue[64];
static int		gHead = 0;
static int		gCount = 0;
static bool		gActive = false;

static void Flush(void)
{
	gHead = 0;
	gCount = 0;
}

void TypedInput_Start(void)
{
	Flush();
	gActive = true;
}

void TypedInput_Stop(void)
{
	Flush();
	gActive = false;
}

static void Push(char c)
{
	if (!gActive)
		return;
	if (gCount == (int) sizeof(gQueue))		// full: drop the rest rather than overwrite
		return;
	gQueue[(gHead + gCount) % (int) sizeof(gQueue)] = c;
	gCount++;
}

void TypedInput_QueueText(const char* utf8)
{
	if (!utf8)
		return;

	// UTF-8 lead and continuation bytes are all >= 0x80, so checking each byte skips
	// non-ASCII characters without losing the ASCII ones after them.
	for (const unsigned char* c = (const unsigned char*) utf8; *c; c++)
	{
		if (*c >= ' ' && *c <= '~')
			Push((char) *c);
	}
}

void TypedInput_QueueKey(SDL_Scancode scancode, SDL_Keymod mod)
{
	if (mod & (SDL_KMOD_ALT | SDL_KMOD_GUI))
		return;

	switch (scancode)
	{
		case SDL_SCANCODE_BACKSPACE:	Push(CHAR_DELETE);			break;
		case SDL_SCANCODE_DELETE:		Push(CHAR_FORWARD_DELETE);	break;
		case SDL_SCANCODE_LEFT:			Push(CHAR_LEFT);			break;
		case SDL_SCANCODE_RIGHT:		Push(CHAR_RIGHT);			break;
		case SDL_SCANCODE_UP:			Push(CHAR_UP);				break;
		case SDL_SCANCODE_DOWN:			Push(CHAR_DOWN);			break;
		case SDL_SCANCODE_RETURN:
		case SDL_SCANCODE_KP_ENTER:		Push(CHAR_RETURN);			break;
		default:													break;
	}
}

char TypedInput_Pop(void)
{
	if (gCount == 0)
		return '\0';

	char c = gQueue[gHead];
	gHead = (gHead + 1) % (int) sizeof(gQueue);
	gCount--;
	return c;
}
