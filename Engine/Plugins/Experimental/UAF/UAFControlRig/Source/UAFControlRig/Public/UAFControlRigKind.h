// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"

#define UE_API UAFCONTROLRIG_API

struct FAssetData;
struct FControlRigAssetStrongReference;

namespace UE::UAF::ControlRig
{
	/**
	 * EUAFControlRigKind
	 *
	 * A rig is classified by its Backwards Solve event, because a rig that has one is authored to sit on
	 * top of an incoming pose. Nothing in a rig states that its forward solve reads the input pose, so
	 * this is a proxy. A rig that modifies the pose without a Backwards Solve event reads as a Generator.
	 */
	enum class EUAFControlRigKind : uint8
	{
		// Produces a full pose (ignores any input pose it might have)
		Generator,

		// Modifies the pose that reaches it
		Modifier,
	};

	/**
	 * The kind of a loaded rig.
	 *
	 * The caller must have loaded the rig. An invalid reference reports Generator, which is what a node
	 * with no rig produces.
	 */
	[[nodiscard]] UE_API EUAFControlRigKind GetControlRigKind(const FControlRigAssetStrongReference& Reference);

	/**
	 * The kind of a rig that is not loaded, read from the asset registry.
	 *
	 * Unset when the necessary asset tags are missing which is the case for an old asset.
	 *
	 * This reports a rig derived from UFKControlRig as a Generator, unlike the overload above. The tags
	 * describe the rig's events, and they say nothing about the class it derives from.
	 */
	[[nodiscard]] UE_API TOptional<EUAFControlRigKind> GetControlRigKind(const FAssetData& AssetData);
}

#undef UE_API
