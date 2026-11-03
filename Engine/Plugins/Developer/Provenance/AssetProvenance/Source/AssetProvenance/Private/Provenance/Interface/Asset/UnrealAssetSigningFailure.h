// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "UObject/SoftObjectPath.h"

namespace UE::AssetProvenance
{
/** An asset-level signing call failed because the asset holds sensitive data and no storage service is configured or registered. */
struct FUnrealAssetSigningFailure
{
	/** The asset whose provenance was not signed. */
	FSoftObjectPath Asset;
};

/** Broadcast on the game thread for every FUnrealAssetSigningFailure. @see FUnrealAssetProvenanceManager::OnSigningFailed() */
using FOnUnrealAssetSigningFailed = TMulticastDelegate<void(const FUnrealAssetSigningFailure&)>;
}
