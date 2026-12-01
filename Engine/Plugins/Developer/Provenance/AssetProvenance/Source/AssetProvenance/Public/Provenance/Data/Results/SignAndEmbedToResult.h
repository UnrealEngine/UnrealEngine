// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Interface/Write/IPendingRollForward.h"
#include "Templates/UniquePtr.h"

namespace UE::AssetProvenance
{
/** What a successful IDataProvenance::SignAndEmbedTo produced. */
struct FSignAndEmbedToResult
{
	/** Set if and only if the call asked for ESignManifestFlags::RollForward. */
	TUniquePtr<IPendingRollForward> PendingRollForward;
};
}
