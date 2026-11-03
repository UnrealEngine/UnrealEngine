// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Options/ESignAndEmbedCustomFlags.h"

namespace UE::AssetProvenance
{
/** @see IUnrealAssetEditScope::SignAsset */
struct FSignUnrealAssetOptions
{
	/** Read the package back after signing and check the manifest validates against it. @see FSignAndEmbedCustomOptions */
	bool bVerifyAfterSigning = true;

	/** @see ESignAndEmbedCustomFlags */
	ESignAndEmbedCustomFlags Flags = ESignAndEmbedCustomFlags::None;
};
}
