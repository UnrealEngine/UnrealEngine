// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Provenance/Interface/Asset/EUnstorableSensitiveDataOutcome.h"
#include "UObject/SoftObjectPath.h"

namespace UE::AssetProvenance
{
/** An asset-level signing call met sensitive data, and no storage service is configured or registered. */
struct FUnstorableSensitiveData
{
	/** The asset whose provenance holds the sensitive data. */
	FSoftObjectPath Asset;

	EUnstorableSensitiveDataOutcome Outcome = EUnstorableSensitiveDataOutcome::NotSigned;
};

/** Broadcast on the game thread for every FUnstorableSensitiveData. @see IUnrealAssetProvenanceManager::OnSensitiveDataUnstorable() */
using FOnUnstorableSensitiveData = TMulticastDelegate<void(const FUnstorableSensitiveData&)>;
}
