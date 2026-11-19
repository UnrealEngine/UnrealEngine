// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

/** Features that request the HZB on the mobile renderer. */
enum class EMobileHZBRequesters : uint8
{
	None = 0,
	AmbientOcclusion = 1 << 0,
	InstanceOcclusionCulling = 1 << 1,
	ScreenSpaceReflections = 1 << 2,
};
ENUM_CLASS_FLAGS(EMobileHZBRequesters);

/**
 * Mobile HZB decision, made once in FMobileSceneRenderer::InitViews. Building the HZB samples scene depth after the main pass,
 * so it also decides whether scene depth is stored; consumers read this instead of upgrading depth storage themselves.
 */
struct FMobileHZBDepthDecision
{
	EMobileHZBRequesters Requesters = EMobileHZBRequesters::None;

	bool ShouldRenderHZB() const { return Requesters != EMobileHZBRequesters::None; }
	bool RequiresStoredDepth() const { return ShouldRenderHZB(); }
};
