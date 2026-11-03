// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Options/EUnrealAssetSignToSidecarFlags.h"

namespace UE::AssetProvenance
{
/** @see IUnrealAssetProvenance::SignToSidecar */
struct FUnrealAssetSignToSidecarOptions
{
	/** Flags for signing a asset's manifest into a sidecar file. */
	EUnrealAssetSignToSidecarFlags Flags = EUnrealAssetSignToSidecarFlags::None;
};
}
