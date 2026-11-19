// Copyright Epic Games, Inc. All Rights Reserved.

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
