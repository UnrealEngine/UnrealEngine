// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

namespace UE::AssetProvenance
{
class IProvenanceStandard;
class IProvenanceStandardSigningSetup;

/**
 * Everything a provenance standard registers with IAssetProvenanceModule, in one call.
 * Unregistering the standard removes all of it.
 *
 * @see IAssetProvenanceModule::RegisterProvenanceStandard
 */
struct FProvenanceStandardRegistration
{
	/** The standard's API. */
	TSharedRef<IProvenanceStandard> Standard;

	/** Optional. Sets up signing for the standard when nothing is configured, and reports whether its signing works. */
	TSharedPtr<IProvenanceStandardSigningSetup> SigningSetup;
};
}
