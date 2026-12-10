// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

struct FMassRenderStateBinding;

namespace UE::MassEngine::RenderState
{
	/**
	 * The decal kind: one decal primitive (FDecalPrimitive) per entity authoring FMassDecalFragment and FMassDecalInstanceFragment.
	 * Driven through FMassDecalRenderStateHelper.
	 */
	const FMassRenderStateBinding& GetDecalBinding();
}
