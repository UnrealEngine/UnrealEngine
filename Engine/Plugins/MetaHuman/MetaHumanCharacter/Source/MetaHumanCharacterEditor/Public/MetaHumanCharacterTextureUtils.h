// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Misc/NotNull.h"

class FText;
class UTexture2D;

namespace UE::MetaHuman::CharacterTextureUtils
{
	/**
	 * Pixels below this value in a hidden face map signal that the geometry covering this pixel is 
	 * hidden and should be removed.
	 */
	constexpr float HiddenFaceMapPixelValueThreshold = 0.1f;

	/**
	 * Combines the source hidden face maps onto a provided destination map, so that multiple sets 
	 * of hidden faces can be removed in one call.
	 * 
	 * DestinationMap only needs to be a valid UTexture2D object. It doesn't need to be initialized 
	 * in any particular way.
	 * 
	 * Returns false if the inputs are invalid in some way (e.g. zero size source texture) and sets
	 * OutFailureReason to an explanation for the failure.
	 */
	bool METAHUMANCHARACTEREDITOR_API TryCombineHiddenFaceMaps(TNotNull<UTexture2D*> DestinationMap, TConstArrayView<TNotNull<UTexture2D*>> SourceMaps, FText& OutFailureReason);
}
