// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "AssetRegistry/AssetData.h"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Holds asset registry data for a single matched asset entry shown in the object details view.
 */
struct FAssetInfoNode
{
	FSoftObjectPath ActorPath;
	FAssetData AssetData;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler
