// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Results/SignToSidecarResult.h"
#include "Provenance/Data/Sensitive/ESensitiveDataSignOutcome.h"

namespace UE::AssetProvenance
{
/** What a successful DataProvenanceSigningUtils::SignToSidecar produced. */
struct FSignToSidecarWithSettingsResult
{
	/** What IDataProvenance::SignToSidecar returned, including its pending roll forward. */
	FSignToSidecarResult Signed;

	/** What happened to the working manifest's sensitive data. */
	ESensitiveDataSignOutcome SensitiveData = ESensitiveDataSignOutcome::NoneFound;
};
}
