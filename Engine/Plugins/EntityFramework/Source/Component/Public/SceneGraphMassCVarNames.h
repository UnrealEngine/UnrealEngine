// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

// Console variable names for the SceneGraph Mass toggles, shared between the registration
// sites and the code that looks them up or names them in messages, so the two cannot drift apart.
namespace UE::SceneGraphConfig
{
	inline constexpr const TCHAR* MassRenderingEnabledCVarName = TEXT("SceneGraph.Mass.Rendering.Enabled");
	inline constexpr const TCHAR* MassAutoISMRenderingEnabledCVarName = TEXT("SceneGraph.Mass.Rendering.AutoISM.Enabled");
	inline constexpr const TCHAR* MassLightsRenderingEnabledCVarName = TEXT("SceneGraph.Mass.Rendering.Lights.Enabled");
	inline constexpr const TCHAR* MassAudioEnabledCVarName = TEXT("SceneGraph.Mass.Audio.Enabled");
	inline constexpr const TCHAR* MassBodyInstancesInitializationEnabledCVarName = TEXT("SceneGraph.Mass.BodyInstancesInitialization.Enabled");
	inline constexpr const TCHAR* MassCustomPrimitiveDataEnabledCVarName = TEXT("SceneGraph.Mass.CustomPrimitiveData.Enabled");
	inline constexpr const TCHAR* MassTestCustomPrimitiveDataGridMaterialPathCVarName = TEXT("SceneGraph.Mass.Test.CustomPrimitiveData.GridMaterialPath");

	// Registered by UnrealEd, which the SceneGraph modules cannot include, so only the lookups share this name.
	inline constexpr const TCHAR* EnableITFVisualizerCVarName = TEXT("Editor.EnableITFVisualizer");
} // UE::SceneGraphConfig
