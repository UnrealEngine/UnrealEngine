// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/SoftObjectPath.h"

namespace UE::AssetProvenance::Sensitivity
{
/** Which asset a new storage holds the sensitive data of. */
struct FUnrealAssetStorageArgs
{
	/** Where the asset is when the storage is created. It may be renamed or moved later. Must not be written into the service data or the URLs. */
	FSoftObjectPath Asset;
};
}
