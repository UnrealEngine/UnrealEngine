// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Use ShaderPrint to debug print from any shader type.
// Call BeginViews() at the start of a view group to init the debug output buffer.
// Call DrawGlobalToView() or DrawView() to composite the debug data to the final render target.
// Call EndViews() at the end of the view group to tidy up.

// The shader HLSL code should include the ShaderPrintCommon.ush and use the ShaderPrint*() functions.
// The shader C++ code needs to bind the buffers required to capture the debug print. See ShaderPrintParameters.h for this. 

// Named ShaderPrint contexts are created with GetOrCreateShaderPrintData() and drawn with DrawView(), see ShaderPrintParameters.h.

#pragma once

#include "CoreMinimal.h"

class FRDGBuilder;
class FViewInfo;
struct FScreenPassTexture;
struct FShaderPrintData;

namespace ShaderPrint
{
	// Allocate the debug print buffer associated with the view
	void BeginViews(FRDGBuilder& GraphBuilder, TArrayView<FViewInfo> Views);
	// Draw info from the debug print buffer to the given output target
	void DrawGlobalToView(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& OutputTexture, const FScreenPassTexture& DepthTexture);
	// Release the debug print buffer associated with the view
	void EndViews(TArrayView<FViewInfo> Views);

	// Get the data of the view's global ShaderPrint, set up by BeginViews()
	const FShaderPrintData& GetGlobalShaderPrintData(const FViewInfo& View);
	FShaderPrintData& GetGlobalShaderPrintData(FViewInfo& View);
}
