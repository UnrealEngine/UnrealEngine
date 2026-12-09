// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "PoseSearch/PoseSearchContext.h"
#include "PoseSearch/PoseSearchDerivedData.h"
#include "PoseSearch/PoseSearchFeatureChannel.h"
#include "PoseSearch/PoseSearchIndex.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class UPoseSearchDatabase;
class UPoseSearchSchema;

namespace UE::PoseSearch
{

struct FTraceMotionMatchingStateDatabaseEntry;

/**
 * Returns the database that the trace recorded with DatabaseId, found by the object path the trace recorded. The database is loaded
 * synchronously when it is not in memory. Returns null when the current Rewind Debugger session has no such database, or it cannot be loaded.
 */
UPoseSearchDatabase* ResolveDatabaseFromId(uint64 DatabaseId);

class FDebuggerDatabaseSharedData : public TSharedFromThis<FDebuggerDatabaseSharedData>
{
public:
	TWeakObjectPtr<UPoseSearchDatabase> SourceDatabase;
	
	UE_DEPRECATED(5.7, "Use GetNameSafe(SourceDatabase.Get()) instead")
	FString DatabaseName = "";
	UE_DEPRECATED(5.7, "Use GetPathNameSafe(SourceDatabase.Get()) instead")
	FString DatabasePath = "";
	
	TAlignedArray<float> QueryVector;
	TAlignedArray<float> PCAQueryVector;
};

class FDebuggerDatabaseRowData : public TSharedFromThis<FDebuggerDatabaseRowData>
{
public:
	explicit FDebuggerDatabaseRowData(TSharedRef<FDebuggerDatabaseSharedData> InSharedData) : SharedData(InSharedData) {}
	bool IsValid() const { return PoseIdx != INDEX_NONE; }

	int32 PoseIdx = INDEX_NONE;
	EPoseCandidateFlags PoseCandidateFlags = EPoseCandidateFlags::None;
	FString AssetName = "";
	FString AssetPath = "";
	int32 DbAssetIdx = 0;
	int32 AnimFrame = 0;
	float AnimPercentage = 0.0f;
	float AssetTime = 0.0f;
	bool bMirrored = false;
	bool bLooping = false;
	FVector BlendParameters = FVector::Zero();
	FPoseSearchCost PoseCost;
	FLinearColor CostColor = FLinearColor::White;
	float PosePCACost = 0.f;
	FLinearColor PCACostColor = FLinearColor::White;
	TArray<float> CostBreakdowns;
	TArray<FLinearColor> CostBreakdownsColors;
	TArray<float> CostVector;

	/** Index of the traced database entry the row comes from. */
	int32 SourceDatabaseEntryIndex = INDEX_NONE;
	/** Index of the traced pose entry the row comes from, in its database entry. INDEX_NONE for a database pose the trace did not record. */
	int32 SourcePoseEntryIndex = INDEX_NONE;

	TSharedRef<FDebuggerDatabaseSharedData> SharedData;
};

/** Groups the feature channels of the schemas of the searched databases by label, to break the pose costs down by channel. */
class FCostBreakDownData
{
public:
	FCostBreakDownData() = default;
	FCostBreakDownData(TConstArrayView<const UPoseSearchDatabase*> Databases, bool bIncludeSubChannels, ELabelFormat LabelFormat);

	/** Fills the CostBreakdowns of each row with its cost for every label. */
	void ProcessData(TArray<TSharedRef<FDebuggerDatabaseRowData>>& InOutUnfilteredDatabaseRows) const;

	bool AreLabelsEqualTo(const TConstArrayView<FText> OtherLabels) const;
	const TArray<FText> GetLabels() const;

	/** Whether a channel of Schema has the label at LabelIndex. A row of a database with another schema has zero cost for that label. */
	bool HasSchemaChannel(int32 LabelIndex, const UPoseSearchSchema* Schema) const;

private:
	void AnalyzeChannelRecursively(TLabelBuilder& LabelBuilder, const UPoseSearchFeatureChannel* Channel, bool bIncludeSubChannels, ELabelFormat LabelFormat);

	struct FLabelToChannels
	{
		FText Label;
		TArray<const UPoseSearchFeatureChannel*> Channels; // NoTe: channels can be from different schemas
	};
	TArray<FLabelToChannels> LabelToChannels;
};

struct FDebuggerDatabaseRowsOptions
{
	/** Also break the costs down by the sub-channels of each channel, as the Channels Breakdown option of the debugger does. */
	bool bIncludeSubChannels = false;

	/** Also add a row, flagged DiscardedBy_Search, for every pose of a database that the trace did not record. */
	bool bAddUnrecordedPoses = false;

	ELabelFormat LabelFormat = ELabelFormat::Full_Vertical;

	/** Selects the traced pose entries to add rows for, by database entry index and pose entry index. Unset adds a row for every traced pose entry. */
	TFunction<bool(int32 DatabaseEntryIndex, int32 PoseEntryIndex)> PoseEntryFilter;
};

struct FDebuggerDatabaseRows
{
	TArray<TSharedRef<FDebuggerDatabaseRowData>> Rows;
	FCostBreakDownData CostBreakDownData;

	/** Whether a database uses the PCA KD-tree search mode with a query that matches its schema, so its rows have a PCA cost. */
	bool bHasPCACost = false;

	/** For each traced database entry, the result of the index build request of its database. Unset when the database could not be loaded. */
	TArray<TOptional<EAsyncBuildIndexResult>> IndexBuildResults;
};

/**
 * Builds the rows of the debugger database view from the traced database entries of one search result.
 * A row combines the traced pose entry with data read from the database asset: the asset of the pose, its time, and the cost of each channel.
 * A database that cannot be loaded, or whose search index is not built yet, has no rows. Building the index is requested, and continues on later ticks.
 */
void BuildDatabaseRows(TConstArrayView<FTraceMotionMatchingStateDatabaseEntry> DatabaseEntries, const FDebuggerDatabaseRowsOptions& Options, FDebuggerDatabaseRows& OutRows);

} // namespace UE::PoseSearch
