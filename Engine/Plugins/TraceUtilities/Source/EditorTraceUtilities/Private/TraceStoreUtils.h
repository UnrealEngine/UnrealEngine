// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

namespace UE::EditorTraceUtilities::TraceStoreUtils
{

/** Which timestamp is compared when picking the most recent trace in a folder. */
enum class ESelectLatestTraceCriteria : uint32
{
	None,
	CreatedTime,
	ModifiedTime,
};

/**
 * Returns the directory the trace server keeps its traces in, querying the store client on the first call and
 * caching the result. Returns an empty string when the store cannot be reached, having reported why to the
 * "UnrealInsights" message log.
 */
const FString& GetTraceStorePath();

/**
 * Returns the full path of the most recent .utrace file in InFolder, or an empty string when it holds none.
 * Passing ESelectLatestTraceCriteria::None always returns an empty string.
 */
FString GetLatestTraceFileFromFolder(const FString& InFolder, ESelectLatestTraceCriteria InCriteria);

/**
 * Opens the trace store directory in the platform file explorer, selecting the most recent trace within it
 * unless InCriteria is None. Falls back to the directory itself when it holds no trace to select.
 */
void ExploreTraceStoreDirectory(ESelectLatestTraceCriteria InCriteria);

/** Opens the most recent trace in InFolder in Unreal Insights. Does nothing when the folder holds none. */
void OpenLatestTraceFromFolder(const FString& InFolder, ESelectLatestTraceCriteria InCriteria);

} // namespace UE::EditorTraceUtilities::TraceStoreUtils
