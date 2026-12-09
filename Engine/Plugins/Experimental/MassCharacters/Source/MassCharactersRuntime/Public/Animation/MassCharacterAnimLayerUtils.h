// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "Skinning/AnimSequenceTransformProviderCommon.h"

/**
 * Addressing helpers for the per entity ISKM layer arrays. The arrays are sparse and keyed by LayerIndex;
 * two entries claiming one index is a hard check when the layers are applied.
 */
namespace UE::MassCharacters::Layers
{
	/**
	 * Highest addressable overlay layer. Layer 0 is the AutoPlay track. This is the engine ceiling; the real
	 * limit is however many layers the entity's provider asset declares.
	 */
	inline constexpr uint8 MaxOverlayLayerIndex = ASTP_MAX_ANIM_SEQUENCE_LAYERS - 1;

	/** Returns whether Index names a usable overlay layer, ignoring the provider's own narrower bound. */
	inline bool IsUsableOverlayLayer(const uint8 Index)
	{
		return Index > 0 && Index <= MaxOverlayLayerIndex;
	}

	/** Returns the entry driving LayerIndex, adding one at zero weight if it is not there yet. */
	template<typename LayerDataType, typename AllocatorType>
	LayerDataType& FindOrAddLayer(TArray<LayerDataType, AllocatorType>& Layers, const uint8 LayerIndex)
	{
		for (LayerDataType& Layer : Layers)
		{
			if (Layer.LayerIndex == LayerIndex)
			{
				return Layer;
			}
		}

		LayerDataType& NewLayer = Layers.AddDefaulted_GetRef();
		NewLayer.LayerIndex = LayerIndex;
		return NewLayer;
	}

	/** Returns the entry driving LayerIndex, or null when this entity is not providing it. */
	template<typename LayerDataType, typename AllocatorType>
	LayerDataType* FindLayer(TArray<LayerDataType, AllocatorType>& Layers, const uint8 LayerIndex)
	{
		return Layers.FindByPredicate([LayerIndex](const LayerDataType& Layer) { return Layer.LayerIndex == LayerIndex; });
	}

	/**
	 * Drops the entry driving LayerIndex, if any. Order within the array carries no meaning. Shrinking is
	 * suppressed so an inline allocator keeps its secondary block across a layer being disabled and restored.
	 */
	template<typename LayerDataType, typename AllocatorType>
	void RemoveLayer(TArray<LayerDataType, AllocatorType>& Layers, const uint8 LayerIndex)
	{
		Layers.RemoveAllSwap([LayerIndex](const LayerDataType& Layer)
		{
			return Layer.LayerIndex == LayerIndex;
		}, EAllowShrinking::No);
	}
}
