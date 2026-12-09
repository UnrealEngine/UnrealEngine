// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
