// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PoseSearchDebuggerDatabaseRowData.h"
#include "Animation/AnimationSettings.h"
#include "Common/ProviderLock.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchDerivedData.h"
#include "PoseSearch/PoseSearchFeatureChannel.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "PoseSearch/Trace/PoseSearchTraceLogger.h"
#include "UObject/SoftObjectPtr.h"

namespace UE::PoseSearch
{

UPoseSearchDatabase* ResolveDatabaseFromId(uint64 DatabaseId)
{
	UPoseSearchDatabase* Database = nullptr;
	if (const TraceServices::IAnalysisSession* AnalysisSession = IRewindDebugger::Instance()->GetAnalysisSession())
	{
		if (const IGameplayProvider* GameplayProvider = AnalysisSession->ReadProvider<IGameplayProvider>(IGameplayProvider::ProviderName))
		{
			FString PathName;
			{
				TraceServices::FProviderReadScopeLock ProviderReadScope(*GameplayProvider);
				if (const FObjectInfo* DatabaseInfo = GameplayProvider->FindObjectInfo(DatabaseId))
				{
					PathName = DatabaseInfo->PathName;
				}
			}

			if (!PathName.IsEmpty())
			{
				Database = TSoftObjectPtr<UPoseSearchDatabase>(FSoftObjectPath(PathName)).LoadSynchronous();
			}
		}
	}
	return Database;
}

static FORCEINLINE float ArraySum(TConstArrayView<float> View, int32 StartIndex, int32 Offset)
{
	float Sum = 0.f;
	const int32 EndIndex = StartIndex + Offset;
	for (int32 i = StartIndex; i < EndIndex; ++i)
	{
		Sum += View[i];
	}
	return Sum;
}

FCostBreakDownData::FCostBreakDownData(TConstArrayView<const UPoseSearchDatabase*> Databases, bool bIncludeSubChannels, ELabelFormat LabelFormat)
{
	// processing all the Databases to collect the LabelToChannels
	TLabelBuilder LabelBuilder;
	for (const UPoseSearchDatabase* Database : Databases)
	{
		for (const TObjectPtr<UPoseSearchFeatureChannel>& ChannelPtr : Database->Schema->GetChannels())
		{
			AnalyzeChannelRecursively(LabelBuilder, ChannelPtr.Get(), bIncludeSubChannels, LabelFormat);
		}
	}
}

void FCostBreakDownData::ProcessData(TArray<TSharedRef<FDebuggerDatabaseRowData>>& InOutUnfilteredDatabaseRows) const
{
	for (TSharedRef<FDebuggerDatabaseRowData>& UnfilteredDatabaseRowRef : InOutUnfilteredDatabaseRows)
	{
		FDebuggerDatabaseRowData& UnfilteredDatabaseRow = UnfilteredDatabaseRowRef.Get();
		UnfilteredDatabaseRow.CostBreakdowns.AddDefaulted(LabelToChannels.Num());

		for (int32 LabelToChannelIndex = 0; LabelToChannelIndex < LabelToChannels.Num(); ++LabelToChannelIndex)
		{
			const FLabelToChannels& LabelToChannel = LabelToChannels[LabelToChannelIndex];

			// there should only be at most one channel per schema with the unique label,
			// but we'll keep this generic allowing multiple channels from the same schema having the same label.
			// the cost will be the sum of all the channels cost
			float CostBreakdown = 0.f;
			for (const UPoseSearchFeatureChannel* Channel : LabelToChannel.Channels)
			{
				// checking if the row is associated to the Channel
				if (UnfilteredDatabaseRow.SharedData->SourceDatabase->Schema == Channel->GetSchema())
				{
					CostBreakdown += ArraySum(UnfilteredDatabaseRow.CostVector, Channel->GetChannelDataOffset(), Channel->GetChannelCardinality());
				}
			}
			UnfilteredDatabaseRow.CostBreakdowns[LabelToChannelIndex] = CostBreakdown;
		}
	}
}

bool FCostBreakDownData::AreLabelsEqualTo(const TConstArrayView<FText> OtherLabels) const
{
	if (LabelToChannels.Num() != OtherLabels.Num())
	{
		return false;
	}

	for (int32 i = 0; i < LabelToChannels.Num(); ++i)
	{
		if (!LabelToChannels[i].Label.EqualTo(OtherLabels[i]))
		{
			return false;
		}
	}

	return true;
}

const TArray<FText> FCostBreakDownData::GetLabels() const
{
	TArray<FText> Labels;
	for (const FLabelToChannels& LabelToChannel : LabelToChannels)
	{
		Labels.Add(LabelToChannel.Label);
	}
	return Labels;
}

bool FCostBreakDownData::HasSchemaChannel(int32 LabelIndex, const UPoseSearchSchema* Schema) const
{
	return LabelToChannels.IsValidIndex(LabelIndex) && LabelToChannels[LabelIndex].Channels.ContainsByPredicate([Schema](const UPoseSearchFeatureChannel* Channel)
	{
		return Channel->GetSchema() == Schema;
	});
}

void FCostBreakDownData::AnalyzeChannelRecursively(TLabelBuilder& LabelBuilder, const UPoseSearchFeatureChannel* Channel, bool bIncludeSubChannels, ELabelFormat LabelFormat)
{
	LabelBuilder.Reset();
	const FText Label = FText::FromString(Channel->GetLabel(LabelBuilder, LabelFormat).ToString());

	bool bLabelFound = false;
	for (int32 i = 0; i < LabelToChannels.Num(); ++i)
	{
		if (LabelToChannels[i].Label.EqualTo(Label))
		{
			LabelToChannels[i].Channels.AddUnique(Channel);
			bLabelFound = true;
		}
	}
	if (!bLabelFound)
	{
		LabelToChannels.AddDefaulted();
		LabelToChannels.Last().Label = Label;
		LabelToChannels.Last().Channels.Add(Channel);
	}

	if (bIncludeSubChannels)
	{
		for (const TObjectPtr<UPoseSearchFeatureChannel>& SubChannelPtr : Channel->GetSubChannels())
		{
			if (const UPoseSearchFeatureChannel* SubChannel = SubChannelPtr.Get())
			{
				AnalyzeChannelRecursively(LabelBuilder, SubChannel, bIncludeSubChannels, LabelFormat);
			}
		}
	}
}

static void AddUnfilteredDatabaseRow(const UPoseSearchDatabase* Database, TConstArrayView<float> DynamicWeightsSqrt,
	TArray<TSharedRef<FDebuggerDatabaseRowData>>& UnfilteredDatabaseRows, TSharedRef<FDebuggerDatabaseSharedData> SharedData,
	int32 DbPoseIdx, EPoseCandidateFlags PoseCandidateFlags, TConstArrayView<uint32> PoseToPCAValuesVectorIndexes,
	int32 SourceDatabaseEntryIndex, int32 SourcePoseEntryIndex, const FPoseSearchCost& Cost = FPoseSearchCost())
{
	const FSearchIndex& SearchIndex = Database->GetSearchIndex();
	if (const FSearchIndexAsset* SearchIndexAsset = SearchIndex.GetAssetForPoseSafe(DbPoseIdx))
	{
		TSharedRef<FDebuggerDatabaseRowData>& Row = UnfilteredDatabaseRows.Add_GetRef(MakeShared<FDebuggerDatabaseRowData>(SharedData));

		const float Time = Database->GetNormalizedAssetTime(DbPoseIdx);

		Row->PoseIdx = DbPoseIdx;
		Row->PoseCandidateFlags = PoseCandidateFlags;
		Row->DbAssetIdx = SearchIndexAsset->GetSourceAssetIdx();
		Row->AssetTime = Time;
		Row->bMirrored = SearchIndexAsset->IsMirrored();
		Row->SourceDatabaseEntryIndex = SourceDatabaseEntryIndex;
		Row->SourcePoseEntryIndex = SourcePoseEntryIndex;

		Row->CostVector.SetNum(Database->Schema->SchemaCardinality);
		TArray<float> BufferUsedForReconstruction;
		const TConstArrayView<float> PoseValues = SearchIndex.GetPoseValuesSafe(DbPoseIdx, BufferUsedForReconstruction);

		// in case we modify the schema while PIE is paused and displaying the Pose Search Editor, we could end up with a stale State with a SharedData->QueryVector saved with the previous schema
		// so the cardinality of SharedData->QueryVector and PoseValues don't match. In that case we just use PoseValues as query to have all costs set to zero
		const bool bIsQueryVectorValid = SharedData->QueryVector.Num() == PoseValues.Num();
		const TConstArrayView<float> QueryVector = bIsQueryVectorValid ? TConstArrayView<float>(SharedData->QueryVector) : TConstArrayView<float>(PoseValues);

		CompareFeatureVectors(PoseValues, QueryVector, DynamicWeightsSqrt, Row->CostVector);

		if (Cost.IsValid())
		{
			Row->PoseCost = Cost;
		}
		else
		{
			// @todo: gather ContinuingPoseCostAddend, ContinuingInteractionCostAddend, and ContinuingContextInteractionCostAddend properly to reconstruct the real FPoseSearchCost
			const float ContinuingPoseCostAddend = 0.f;
			const float ContinuingInteractionCostAddend = 0.f;
			const float ContinuingContextInteractionCostAddend = 0.f;
			Row->PoseCost = FPoseSearchCost(ArraySum(Row->CostVector, 0, Database->Schema->SchemaCardinality), SearchIndex.PoseMetadata[DbPoseIdx].GetCostAddend(), ContinuingPoseCostAddend, ContinuingInteractionCostAddend, ContinuingContextInteractionCostAddend);
		}

		if (!SharedData->PCAQueryVector.IsEmpty())
		{
			const int32 PCAValuesVectorIdx = PoseToPCAValuesVectorIndexes.IsEmpty() ? DbPoseIdx : PoseToPCAValuesVectorIndexes[DbPoseIdx];
			if (PCAValuesVectorIdx >= 0)
			{
				TConstArrayView<float> PCAPoseValues = SearchIndex.GetPCAPoseValues(PCAValuesVectorIdx);
				if (SharedData->PCAQueryVector.Num() == PCAPoseValues.Num())
				{
					Row->PosePCACost = CompareFeatureVectors(SharedData->PCAQueryVector, PCAPoseValues);
				}
			}
		}

		if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAsset = Database->GetDatabaseAnimationAsset(SearchIndexAsset->GetSourceAssetIdx()))
		{
			const FVector BlendParameters = SearchIndexAsset->GetBlendParameters();
			const float PlayLength = DatabaseAsset->GetPlayLength(BlendParameters);
			const UObject* AnimationAsset = DatabaseAsset->GetAnimationAsset();

			Row->AssetName = DatabaseAsset->GetName();
			Row->AssetPath = AnimationAsset ? AnimationAsset->GetPathName() : "";
			Row->bLooping = DatabaseAsset->IsLooping();
			Row->BlendParameters = BlendParameters;

			const float RealAssetTime = Database->GetRealAssetTime(DbPoseIdx);
			const FFrameRate& DefaultFrameRate = UAnimationSettings::Get()->GetDefaultFrameRate();
			Row->AnimFrame = DefaultFrameRate.AsFrameTime(RealAssetTime).RoundToFrame().Value;
			Row->AnimPercentage = FMath::IsNearlyZero(PlayLength) ? 0.f : RealAssetTime / PlayLength;
		}
	}
}

void BuildDatabaseRows(TConstArrayView<FTraceMotionMatchingStateDatabaseEntry> DatabaseEntries, const FDebuggerDatabaseRowsOptions& Options, FDebuggerDatabaseRows& OutRows)
{
	OutRows.Rows.Reset();
	OutRows.bHasPCACost = false;
	OutRows.IndexBuildResults.Reset();

	TArray<uint32> PoseToPCAValuesVectorIndexes;
	TAlignedArray<float> DynamicWeightsSqrtBuffer;
	TArray<const UPoseSearchDatabase*> IndexedDatabases;

	FAsyncPoseSearchDatabasesManagementCache DatabasesManagementCache;
	for (int32 DatabaseEntryIndex = 0; DatabaseEntryIndex < DatabaseEntries.Num(); ++DatabaseEntryIndex)
	{
		const FTraceMotionMatchingStateDatabaseEntry& DbEntry = DatabaseEntries[DatabaseEntryIndex];
		UPoseSearchDatabase* Database = ResolveDatabaseFromId(DbEntry.DatabaseId);
		TOptional<EAsyncBuildIndexResult>& IndexBuildResult = OutRows.IndexBuildResults.AddDefaulted_GetRef();
		if (!Database)
		{
			continue;
		}

		const EAsyncBuildIndexResult DatabaseIndexBuildResult = DatabasesManagementCache(Database);
		IndexBuildResult = DatabaseIndexBuildResult;
		if (DatabaseIndexBuildResult == EAsyncBuildIndexResult::Success)
		{
			IndexedDatabases.Add(Database);

			const FSearchIndex& SearchIndex = Database->GetSearchIndex();
			SearchIndex.GetPoseToPCAValuesVectorIndexes(PoseToPCAValuesVectorIndexes);

			TSharedRef<FDebuggerDatabaseSharedData> SharedData = MakeShared<FDebuggerDatabaseSharedData>();
			SharedData->SourceDatabase = Database;
			SharedData->QueryVector = DbEntry.QueryVector;

			// checking for DbEntry.QueryVector.Num() == Database->Schema->SchemaCardinality to make sure the stored DbEntry data is still aligned with the Database->Schema
			// (this could happen when pausing PIE, change the schema cardinality, scrubbing back to previously recorded data)
			if (Database->PoseSearchMode == EPoseSearchMode::PCAKDTree && DbEntry.QueryVector.Num() == Database->Schema->SchemaCardinality)
			{
				SharedData->PCAQueryVector.SetNumZeroed(Database->GetNumberOfPrincipalComponents());
				SearchIndex.PCAProject(DbEntry.QueryVector, SharedData->PCAQueryVector);
				OutRows.bHasPCACost = true;
			}

			DynamicWeightsSqrtBuffer.SetNumUninitialized(SearchIndex.WeightsSqrt.Num());
			TConstArrayView<float> DynamicWeightsSqrt = Database->CalculateDynamicWeightsSqrt(DynamicWeightsSqrtBuffer);

			for (int32 PoseEntryIndex = 0; PoseEntryIndex < DbEntry.PoseEntries.Num(); ++PoseEntryIndex)
			{
				if (!Options.PoseEntryFilter || Options.PoseEntryFilter(DatabaseEntryIndex, PoseEntryIndex))
				{
					const FTraceMotionMatchingStatePoseEntry& PoseEntry = DbEntry.PoseEntries[PoseEntryIndex];
					AddUnfilteredDatabaseRow(Database, DynamicWeightsSqrt, OutRows.Rows, SharedData, PoseEntry.DbPoseIdx, PoseEntry.PoseCandidateFlags, PoseToPCAValuesVectorIndexes, DatabaseEntryIndex, PoseEntryIndex, PoseEntry.Cost);
				}
			}

			if (Options.bAddUnrecordedPoses)
			{
				bool bAddMissingPoseEntries = false;

				// excluding the already added PoseEntry
				TSet<int32> PoseEntriesIdx;
				for (const FTraceMotionMatchingStatePoseEntry& PoseEntry : DbEntry.PoseEntries)
				{
					PoseEntriesIdx.Add(PoseEntry.DbPoseIdx);

					const bool bIsContinuingPose = EnumHasAnyFlags(PoseEntry.PoseCandidateFlags, EPoseCandidateFlags::Valid_ContinuingPose);
					bAddMissingPoseEntries |= !bIsContinuingPose;
				}

				// adding the missing ones
				if (bAddMissingPoseEntries)
				{
					for (int32 DbPoseIdx = 0; DbPoseIdx < SearchIndex.GetNumPoses(); ++DbPoseIdx)
					{
						if (!PoseEntriesIdx.Find(DbPoseIdx))
						{
							AddUnfilteredDatabaseRow(Database, DynamicWeightsSqrt, OutRows.Rows, SharedData, DbPoseIdx, EPoseCandidateFlags::DiscardedBy_Search, PoseToPCAValuesVectorIndexes, DatabaseEntryIndex, INDEX_NONE);
						}
					}
				}
			}
		}
	}

	OutRows.CostBreakDownData = FCostBreakDownData(IndexedDatabases, Options.bIncludeSubChannels, Options.LabelFormat);
	OutRows.CostBreakDownData.ProcessData(OutRows.Rows);
}

} // namespace UE::PoseSearch
