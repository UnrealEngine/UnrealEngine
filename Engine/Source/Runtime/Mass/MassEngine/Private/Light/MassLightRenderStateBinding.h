// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FMassRenderStateBinding;

namespace UE::MassEngine::RenderState
{
	/**
	 * The light kind: one FLightSceneProxy per entity authoring FMassLightFragment,
	 * FMassLightRadianceFragment and FMassLightInfluenceFragment, through FMassLightRenderStateHelper.
	 * An entity whose light type nothing can present gets FMassLightUnsupportedTag and is logged once.
	 */
	const FMassRenderStateBinding& GetLightBinding();
}
