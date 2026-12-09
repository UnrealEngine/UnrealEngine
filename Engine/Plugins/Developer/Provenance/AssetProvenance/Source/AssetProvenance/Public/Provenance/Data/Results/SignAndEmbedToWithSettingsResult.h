// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
