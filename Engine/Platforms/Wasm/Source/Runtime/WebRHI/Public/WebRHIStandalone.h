// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FRHIViewport;

namespace UE::WebRHI
{
	// Brings WebRHI up as GDynamicRHI without the engine's render resources, for programs that test the RHI directly.
	WEBRHI_API void CreateStandaloneRHI();
	WEBRHI_API void DestroyStandaloneRHI();

	// The colour a Clear load action writes to the viewport's back buffer.
	WEBRHI_API void SetViewportClearColor(FRHIViewport* Viewport, const FLinearColor& Color);

	// How many errors the device has raised outside an error scope since startup, including those no longer logged.
	WEBRHI_API int32 GetNumUncapturedErrors();
}
