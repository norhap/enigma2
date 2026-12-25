#pragma once

#include <stdint.h>

// Based on openATV's Vu+ provider; verify against the target SDK before use.
extern "C" {
typedef unsigned NEXUS_Error;
typedef void *NEXUS_DISPLAYHANDLE;
typedef void *NXPL_PlatformHandle;

typedef enum { NEXUS_BlendFactor_eZero } NEXUS_BlendFactor;
typedef struct
{
	NEXUS_BlendFactor a;
	NEXUS_BlendFactor b;
	bool subtract_cd;
	NEXUS_BlendFactor c;
	NEXUS_BlendFactor d;
	bool subtract_e;
	NEXUS_BlendFactor e;
} NEXUS_BlendEquation;

typedef struct
{
	uint32_t width;
	uint32_t height;
	uint32_t x;
	uint32_t y;
	bool stretch;
	uint32_t clientID;
	uint32_t zOrder;
	NEXUS_BlendEquation colorBlend;
	NEXUS_BlendEquation alphaBlend;
	uint32_t magic;
} NXPL_NativeWindowInfoEXT;

void NXPL_RegisterNexusDisplayPlatform(NXPL_PlatformHandle *handle, NEXUS_DISPLAYHANDLE display);
void NXPL_UnregisterNexusDisplayPlatform(NXPL_PlatformHandle handle);
void NXPL_GetDefaultNativeWindowInfoEXT(NXPL_NativeWindowInfoEXT *info);
void *NXPL_CreateNativeWindowEXT(const NXPL_NativeWindowInfoEXT *info);
void NXPL_DestroyNativeWindow(void *window);
NEXUS_Error NxClient_Join(const void *settings);
void NxClient_Uninit(void);
}
