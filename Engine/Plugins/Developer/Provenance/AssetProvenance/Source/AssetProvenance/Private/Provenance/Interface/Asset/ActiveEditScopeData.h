// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Provenance/Data/Unreal/UnrealAssetInfo.h"

namespace UE::AssetProvenance::UAssetProvenanceDetail
{
/** Queued asset-path updates waiting for the open edit to reconcile them into its tracked manifest. @see FUnrealAssetProvenance::TryBeginEdit. */
struct FActiveEditScopeData
{
	TArray<FUnrealAssetInfo> PendingMoves;
};
}
