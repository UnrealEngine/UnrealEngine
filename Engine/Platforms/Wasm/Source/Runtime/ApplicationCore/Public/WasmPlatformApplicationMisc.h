// Copyright Epic Games, Inc. All Rights Reserved.
// Application misc on Wasm. CreateApplication returns the canvas application
// (FWasmApplication); PumpMessages, which the engine loop calls once a frame, hands it the browser's input events.
// The clipboard is the engine's own text, which the page writes to and reads from the browser's clipboard in its copy, cut and
// paste events (Private/WasmClipboard.h; UE-411653).

#pragma once

#include "GenericPlatform/GenericPlatformApplicationMisc.h"

struct FWasmPlatformApplicationMisc : public FGenericPlatformApplicationMisc
{
	static APPLICATIONCORE_API class GenericApplication* CreateApplication();
	static APPLICATIONCORE_API float GetDPIScaleFactorAtPoint(float X, float Y);
	static APPLICATIONCORE_API void PumpMessages(bool bFromMainLoop);
	/** Keeps the text as the engine's clipboard text; the page puts it on the browser's clipboard (not with the in-process clipboard) */
	static APPLICATIONCORE_API void ClipboardCopy(const TCHAR* Str);
	/** While Slate handles a paste key: that key's own text from the page's paste event (empty when there was none); otherwise
	 *  the engine's clipboard text */
	static APPLICATIONCORE_API void ClipboardPaste(FString& Dest);
};

typedef FWasmPlatformApplicationMisc FPlatformApplicationMisc;
