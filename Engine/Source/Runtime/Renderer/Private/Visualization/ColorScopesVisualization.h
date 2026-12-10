// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

namespace UE::Renderer::ColorScopes
{
	inline const FLazyName ParadeEndpoint(TEXT("PostProcess.ColorScopes.Parade"));
	inline const FLazyName VectorScopeEndpoint(TEXT("PostProcess.ColorScopes.VectorScope"));
	inline const FLazyName HistogramEndpoint(TEXT("PostProcess.ColorScopes.Histogram"));

	/** The output of the PostProcess.ColorScopes.* endpoints. */
	inline const FLazyName ScopeOutput(TEXT("Scope"));
}

/**
 * The color grading view mode of FRenderTargetViewModeCompositor: translates the VisualizeColorGrading show flag to requests for
 * the PostProcess.ColorScopes.* endpoints, and draws the scopes in the corners of the view, with their scales.
 */
namespace UE::Renderer::ColorScopes::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();
}
