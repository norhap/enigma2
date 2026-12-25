#pragma once

#include <stdint.h>

extern "C" {
enum vuInitResult { vuInitFailed, vuInitSuccess };
typedef void *VUGLES_PlatformHandle;
struct VUGLES_NativeWindowInfo
{
	uint32_t width, height, x, y;
	bool stretch;
	uint32_t clientID, zOrder;
};
vuInitResult VUGLES_InitPlatformAndDefaultDisplay(const char *, float *, uint32_t, uint32_t);
void VUGLES_RegisterDisplayPlatform(VUGLES_PlatformHandle *);
void VUGLES_GetDefaultNativeWindowInfo(VUGLES_NativeWindowInfo *);
void *VUGLES_CreateNativeWindow(const VUGLES_NativeWindowInfo *);
void VUGLES_DestroyNativeWindow(void *);
}
