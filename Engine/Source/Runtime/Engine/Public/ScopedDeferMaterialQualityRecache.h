// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class FGlobalComponentRecreateRenderStateContext;

/**
 * While alive, the scalability CVar sink records material quality changes without recaching materials or recreating render state.
 * The caller recaches materials itself, then destroys the passed recreate context (which must be built before the quality changes).
 */
struct FScopedDeferMaterialQualityRecache
{
	ENGINE_API explicit FScopedDeferMaterialQualityRecache(FGlobalComponentRecreateRenderStateContext const& RecreateRenderStateContext);
	FScopedDeferMaterialQualityRecache(FGlobalComponentRecreateRenderStateContext&&) = delete;
	ENGINE_API ~FScopedDeferMaterialQualityRecache();

	UE_NONCOPYABLE(FScopedDeferMaterialQualityRecache);
};
