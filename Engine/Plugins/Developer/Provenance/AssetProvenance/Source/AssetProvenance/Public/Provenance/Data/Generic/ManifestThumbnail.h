// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::AssetProvenance
{
/** The image a manifest records of the asset it describes. @see IProvenanceReader::ReadManifestThumbnail */
struct FManifestThumbnail
{
	/** The encoded image. Never empty. */
	TArray<uint8> Image;

	/** What Image is encoded as, e.g. "image/png" or "image/jpeg". Empty where the manifest does not say. */
	FString MimeType;
};
}
