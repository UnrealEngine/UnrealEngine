// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P3.1, P5.6): application misc on Wasm. CreateApplication returns the canvas application
// (FWasmApplication); PumpMessages, which the engine loop calls once a frame, hands it the browser's input events.

#pragma once

#include "GenericPlatform/GenericPlatformApplicationMisc.h"

struct FWasmPlatformApplicationMisc : public FGenericPlatformApplicationMisc
{
	static APPLICATIONCORE_API class GenericApplication* CreateApplication();
	static APPLICATIONCORE_API float GetDPIScaleFactorAtPoint(float X, float Y);
	static APPLICATIONCORE_API void PumpMessages(bool bFromMainLoop);
};

typedef FWasmPlatformApplicationMisc FPlatformApplicationMisc;
