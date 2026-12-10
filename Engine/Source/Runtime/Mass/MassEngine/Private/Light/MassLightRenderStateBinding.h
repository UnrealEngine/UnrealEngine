// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
