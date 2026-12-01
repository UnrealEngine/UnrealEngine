// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Results/SignAndEmbedToResult.h"
#include "Provenance/Data/Sensitive/ESensitiveDataSignOutcome.h"

namespace UE::AssetProvenance
{
/** What a successful DataProvenanceSigningUtils::SignAndEmbedTo produced. */
struct FSignAndEmbedToWithSettingsResult
{
	/** What IDataProvenance::SignAndEmbedTo returned, including its pending roll forward. */
	FSignAndEmbedToResult Signed;

	/** What happened to the working manifest's sensitive data. */
	ESensitiveDataSignOutcome SensitiveData = ESensitiveDataSignOutcome::NoneFound;
};
}
