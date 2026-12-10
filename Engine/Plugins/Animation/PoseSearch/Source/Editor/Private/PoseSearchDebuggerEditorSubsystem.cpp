// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PoseSearchDebuggerEditorSubsystem.h"

#include "Common/ProviderLock.h"
#include "Editor.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/EnumClassFlags.h"
#include "PoseSearch/PoseSearchContext.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchDefines.h"
#include "PoseSearch/PoseSearchFeatureChannel.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "PoseSearch/Trace/PoseSearchTraceLogger.h"
#include "PoseSearchDebuggerDatabaseRowData.h"
#include "PoseSearchDebuggerView.h"
#include "PoseSearchEditor.h"
#include "Trace/PoseSearchTraceProvider.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Frames.h"
#include "UObject/Stack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PoseSearchDebuggerEditorSubsystem)

namespace UE::PoseSearch::DebuggerEditorSubsystem
{
	/**
	 * Raises Message as a script error, which Python gets as an exception and AI tools as an error result.
	 * A direct C++ call has no script frame to raise it in, so Message is logged as an error instead.
	 */
	static void RaiseError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		else
		{
			UE_LOGF(LogPoseSearchEditor, Error, "%ls", *Message);
		}
	}

	/** Returns the analysis session of RewindDebugger. Raises an error and returns nullptr when no session is active. */
	static const TraceServices::IAnalysisSession* GetAnalysisSession(const IRewindDebugger* RewindDebugger)
	{
		const TraceServices::IAnalysisSession* Session = RewindDebugger ? RewindDebugger->GetAnalysisSession() : nullptr;
		if (!Session)
		{
			const FString Message = TEXT("[NotFound:Session] No Rewind Debugger session is active. Record a play session or load a trace file in the Rewind Debugger.");
			RaiseError(Message);
		}
		return Session;
	}

	/** Returns the gameplay provider of Session. Raises an error and returns nullptr when the session has none. */
	static const IGameplayProvider* GetGameplayProvider(const TraceServices::IAnalysisSession& Session)
	{
		const IGameplayProvider* GameplayProvider = Session.ReadProvider<IGameplayProvider>(IGameplayProvider::ProviderName);
		if (!GameplayProvider)
		{
			const FString Message = TEXT("[NotFound:Session] The Rewind Debugger session has no gameplay data.");
			RaiseError(Message);
		}
		return GameplayProvider;
	}

	/** Returns the Pose Search provider of Session. Raises an error and returns nullptr when the session has none. */
	static const FTraceProvider* GetPoseSearchProvider(const TraceServices::IAnalysisSession& Session)
	{
		const FTraceProvider* PoseSearchProvider = Session.ReadProvider<FTraceProvider>(FTraceProvider::ProviderName);
		if (!PoseSearchProvider)
		{
			const FString Message = TEXT("[NotFound:Session] The Rewind Debugger session has no Pose Search data.");
			RaiseError(Message);
		}
		return PoseSearchProvider;
	}

	static bool FindFrame(const IRewindDebugger& RewindDebugger, const TraceServices::IAnalysisSession& Session, double Time, double& OutTraceTime, TraceServices::FFrame& OutFrame)
	{
		OutTraceTime = Time < 0.0 ? RewindDebugger.CurrentTraceTime() : Time;

		bool bFrameFound = false;
		{
			TraceServices::FAnalysisSessionReadScope SessionReadScope(Session);
			bFrameFound = TraceServices::ReadFrameProvider(Session).GetFrameFromTime(TraceFrameType_Game, OutTraceTime, OutFrame);
		}

		if (!bFrameFound)
		{
			const FString Message = FString::Printf(TEXT("[NotFound:Time] No game frame contains trace time %f."), OutTraceTime);
			RaiseError(Message);
		}
		return bFrameFound;
	}

	static const FTraceMotionMatchingStateMessage* FindSearch(
		const FTraceProvider& PoseSearchProvider,
		int64 AnimInstanceId,
		int32 SearchId,
		const TraceServices::FFrame& Frame,
		double TraceTime,
		double& OutSearchTraceTime)
	{
		const FTraceMotionMatchingStateMessage* Search = nullptr;
		if (!PoseSearchProvider.ReadMotionMatchingStateTimeline(static_cast<uint64>(AnimInstanceId), SearchId, [&Search, &OutSearchTraceTime, &Frame](const FTraceProvider::FMotionMatchingStateTimeline& Timeline)
		{
			Timeline.EnumerateEvents(Frame.StartTime, Frame.EndTime, [&Search, &OutSearchTraceTime](double EventTime, double /*EventEndTime*/, uint32 /*Depth*/, const FTraceMotionMatchingStateMessage& Message)
			{
				Search = &Message;
				OutSearchTraceTime = EventTime;
				return TraceServices::EEventEnumerate::Stop;
			});
		}))
		{
			const FString Message = FString::Printf(TEXT("[NotFound:SearchId] Anim instance %lld recorded no track with SearchId %d. See ListPoseSearchObjects."), AnimInstanceId, SearchId);
			RaiseError(Message);
			return nullptr;
		}

		if (!Search)
		{
			const FString Message = FString::Printf(TEXT("[NotFound:Time] Track %d of anim instance %lld did not search in the game frame that contains trace time %f. See GetSearchResults."), SearchId, AnimInstanceId, TraceTime);
			RaiseError(Message);
		}
		return Search;
	}

	static FPoseSearchDebuggerSearchResult MakeSearchResult(const FTraceMotionMatchingStateMessage& Message, double TraceTime)
	{
		FPoseSearchDebuggerSearchResult SearchResult;
		SearchResult.AnimInstanceId = static_cast<int64>(Message.AnimInstanceId);
		SearchResult.SearchId = Message.GetSearchId();
		SearchResult.TraceTime = TraceTime;
		SearchResult.RecordingTime = Message.RecordingTime;
		SearchResult.SearchBestCost = Message.SearchBestCost;
		SearchResult.SearchBruteForceCost = Message.SearchBruteForceCost;
		SearchResult.SearchBestPosePos = Message.SearchBestPosePos;
		SearchResult.InterruptMode = Message.InterruptMode;
		SearchResult.ElapsedPoseSearchTime = Message.ElapsedPoseSearchTime;
		SearchResult.AssetPlayerTime = Message.AssetPlayerTime;
		SearchResult.DeltaTime = Message.DeltaTime;
		SearchResult.Playrate = Message.Playrate;
		SearchResult.SimLinearVelocity = Message.SimLinearVelocity;
		SearchResult.SimAngularVelocity = Message.SimAngularVelocity;
		SearchResult.AnimLinearVelocity = Message.AnimLinearVelocity;
		SearchResult.AnimAngularVelocity = Message.AnimAngularVelocity;
		SearchResult.AnimLinearVelocityNoTimescale = Message.AnimLinearVelocityNoTimescale;
		SearchResult.AnimAngularVelocityNoTimescale = Message.AnimAngularVelocityNoTimescale;
		return SearchResult;
	}
} // namespace UE::PoseSearch::DebuggerEditorSubsystem

void UPoseSearchDebuggerEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ToolsetRegistration = MakeUnique<UE::Toolset::FToolsetRegistration>(StaticClass());
}

void UPoseSearchDebuggerEditorSubsystem::Deinitialize()
{
	ToolsetRegistration.Reset();
	Super::Deinitialize();
}

UObject* UPoseSearchDebuggerEditorSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UPoseSearchDebuggerEditorSubsystem>() : nullptr;
}

TArray<FPoseSearchDebuggerObject> UPoseSearchDebuggerEditorSubsystem::ListPoseSearchObjects(int64 AnimInstanceId) const
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::DebuggerEditorSubsystem;

	TArray<FPoseSearchDebuggerObject> Objects;

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* Session = GetAnalysisSession(RewindDebugger);
	if (!Session)
	{
		return Objects;
	}

	const IGameplayProvider* GameplayProvider = GetGameplayProvider(*Session);
	if (!GameplayProvider)
	{
		return Objects;
	}

	const FTraceProvider* PoseSearchProvider = GetPoseSearchProvider(*Session);
	if (!PoseSearchProvider)
	{
		return Objects;
	}

	TraceServices::FProviderReadScopeLock GameplayProviderReadScope(*GameplayProvider);
	TraceServices::FProviderReadScopeLock PoseSearchProviderReadScope(*PoseSearchProvider);

	const auto AddObject = [&Objects, GameplayProvider, PoseSearchProvider](const FObjectInfo& ObjectInfo)
	{
		TArray<FPoseSearchDebuggerSearchSummary> Searches;
		PoseSearchProvider->EnumerateMotionMatchingStateTimelines(ObjectInfo.GetUObjectId(), [&Searches, GameplayProvider](const FTraceProvider::FMotionMatchingStateTimeline& Timeline)
		{
			if (Timeline.GetEventCount() == 0)
			{
				return;
			}

			const FTraceMotionMatchingStateMessage& FirstMessage = Timeline.GetEvent(0);
			FPoseSearchDebuggerSearchSummary& Summary = Searches.AddDefaulted_GetRef();
			Summary.SearchId = FirstMessage.GetSearchId();
			Summary.Name = GenerateSearchName(FirstMessage, GameplayProvider).ToString();
			Summary.StartTime = Timeline.GetStartTime();
			Summary.EndTime = Timeline.GetEndTime();
			Summary.NumResults = static_cast<int32>(Timeline.GetEventCount());
		});

		if (Searches.IsEmpty())
		{
			return;
		}

		Searches.Sort([](const FPoseSearchDebuggerSearchSummary& A, const FPoseSearchDebuggerSearchSummary& B)
		{
			return A.SearchId < B.SearchId;
		});

		FPoseSearchDebuggerObject& Object = Objects.AddDefaulted_GetRef();
		Object.AnimInstanceId = static_cast<int64>(ObjectInfo.GetUObjectId());
		Object.Name = ObjectInfo.Name;
		Object.PathName = ObjectInfo.PathName;
		if (const FClassInfo* ClassInfo = GameplayProvider->FindClassInfo(ObjectInfo.ClassId))
		{
			Object.ClassName = ClassInfo->Name;
		}
		Object.Searches = MoveTemp(Searches);
	};

	// A single anim instance is looked up directly; walking every object in the trace is only needed to list all of them.
	if (AnimInstanceId == 0)
	{
		GameplayProvider->EnumerateObjects(AddObject);
	}
	else if (const FObjectInfo* ObjectInfo = GameplayProvider->FindObjectInfo(static_cast<uint64>(AnimInstanceId)))
	{
		AddObject(*ObjectInfo);
	}

	if (AnimInstanceId != 0 && Objects.IsEmpty())
	{
		const FString Message = FString::Printf(TEXT("[NotFound:AnimInstanceId] Anim instance %lld recorded no motion matching searches. See ListPoseSearchObjects."), AnimInstanceId);
		RaiseError(Message);
	}

	return Objects;
}

TArray<FPoseSearchDebuggerSearchResult> UPoseSearchDebuggerEditorSubsystem::GetSearchResults(
	int64 AnimInstanceId,
	int32 SearchId,
	double StartTime,
	double EndTime,
	float MinBestCost,
	float MaxBestCost,
	int32 MaxResults) const
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::DebuggerEditorSubsystem;

	TArray<FPoseSearchDebuggerSearchResult> Results;

	if (!FMath::IsFinite(StartTime))
	{
		const FString Message = TEXT("[InvalidArgument:StartTime] StartTime must be finite.");
		RaiseError(Message);
		return Results;
	}

	if (!FMath::IsFinite(EndTime))
	{
		const FString Message = TEXT("[InvalidArgument:EndTime] EndTime must be finite.");
		RaiseError(Message);
		return Results;
	}

	if (FMath::IsNaN(MinBestCost))
	{
		const FString Message = TEXT("[InvalidArgument:MinBestCost] MinBestCost must be a number.");
		RaiseError(Message);
		return Results;
	}

	if (FMath::IsNaN(MaxBestCost))
	{
		const FString Message = TEXT("[InvalidArgument:MaxBestCost] MaxBestCost must be a number.");
		RaiseError(Message);
		return Results;
	}

	if (MaxBestCost < MinBestCost)
	{
		const FString Message = TEXT("[InvalidArgument:MaxBestCost] MaxBestCost must not be below MinBestCost.");
		RaiseError(Message);
		return Results;
	}

	if (MaxResults <= 0)
	{
		const FString Message = TEXT("[InvalidArgument:MaxResults] MaxResults must be positive.");
		RaiseError(Message);
		return Results;
	}

	const double IntervalStart = StartTime < 0.0 ? TNumericLimits<double>::Lowest() : StartTime;
	const double IntervalEnd = EndTime < 0.0 ? TNumericLimits<double>::Max() : EndTime;
	if (IntervalEnd < IntervalStart)
	{
		const FString Message = TEXT("[InvalidArgument:EndTime] EndTime must not be before StartTime.");
		RaiseError(Message);
		return Results;
	}

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* Session = GetAnalysisSession(RewindDebugger);
	if (!Session)
	{
		return Results;
	}

	const FTraceProvider* PoseSearchProvider = GetPoseSearchProvider(*Session);
	if (!PoseSearchProvider)
	{
		return Results;
	}

	TraceServices::FProviderReadScopeLock PoseSearchProviderReadScope(*PoseSearchProvider);

	struct FMatch
	{
		double TraceTime = 0.0;
		const FTraceMotionMatchingStateMessage* Message = nullptr;
	};
	TArray<FMatch> Matches;

	const auto ReadTimeline = [&Matches, IntervalStart, IntervalEnd, MinBestCost, MaxBestCost](const FTraceProvider::FMotionMatchingStateTimeline& Timeline)
	{
		Timeline.EnumerateEvents(IntervalStart, IntervalEnd, [&Matches, MinBestCost, MaxBestCost](double EventTime, double /*EventEndTime*/, uint32 /*Depth*/, const FTraceMotionMatchingStateMessage& Message)
		{
			if (Message.SearchBestCost >= MinBestCost && Message.SearchBestCost <= MaxBestCost)
			{
				Matches.Add({ EventTime, &Message });
			}
			return TraceServices::EEventEnumerate::Continue;
		});
	};

	const uint64 InstanceId = static_cast<uint64>(AnimInstanceId);
	if (SearchId == InvalidSearchId)
	{
		if (!PoseSearchProvider->EnumerateMotionMatchingStateTimelines(InstanceId, ReadTimeline))
		{
			const FString Message = FString::Printf(TEXT("[NotFound:AnimInstanceId] Anim instance %lld recorded no motion matching searches. See ListPoseSearchObjects."), AnimInstanceId);
			RaiseError(Message);
			return Results;
		}
	}
	else if (!PoseSearchProvider->ReadMotionMatchingStateTimeline(InstanceId, SearchId, ReadTimeline))
	{
		const FString Message = FString::Printf(TEXT("[NotFound:SearchId] Anim instance %lld recorded no track with SearchId %d. See ListPoseSearchObjects."), AnimInstanceId, SearchId);
		RaiseError(Message);
		return Results;
	}

	Matches.StableSort([](const FMatch& A, const FMatch& B)
	{
		return A.TraceTime < B.TraceTime;
	});

	Results.SetNum(FMath::Min(Matches.Num(), MaxResults));

	for (int32 ResultIndex = 0; ResultIndex < Results.Num(); ++ResultIndex)
	{
		Results[ResultIndex] = MakeSearchResult(*Matches[ResultIndex].Message, Matches[ResultIndex].TraceTime);
	}

	return Results;
}

FPoseSearchDebuggerSearchResult UPoseSearchDebuggerEditorSubsystem::GetSearchResult(int64 AnimInstanceId, int32 SearchId, double Time) const
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::DebuggerEditorSubsystem;

	FPoseSearchDebuggerSearchResult SearchResult;

	if (SearchId == InvalidSearchId)
	{
		const FString Message = TEXT("[InvalidArgument:SearchId] SearchId must identify one track. See ListPoseSearchObjects.");
		RaiseError(Message);
		return SearchResult;
	}

	if (!FMath::IsFinite(Time))
	{
		const FString Message = TEXT("[InvalidArgument:Time] Time must be finite.");
		RaiseError(Message);
		return SearchResult;
	}

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* Session = GetAnalysisSession(RewindDebugger);
	if (!Session)
	{
		return SearchResult;
	}

	const FTraceProvider* PoseSearchProvider = GetPoseSearchProvider(*Session);
	if (!PoseSearchProvider)
	{
		return SearchResult;
	}

	double TraceTime = 0.0;
	TraceServices::FFrame Frame;
	if (!FindFrame(*RewindDebugger, *Session, Time, TraceTime, Frame))
	{
		return SearchResult;
	}

	TraceServices::FProviderReadScopeLock PoseSearchProviderReadScope(*PoseSearchProvider);

	double SearchTraceTime = 0.0;
	const FTraceMotionMatchingStateMessage* Search = FindSearch(*PoseSearchProvider, AnimInstanceId, SearchId, Frame, TraceTime, SearchTraceTime);
	if (!Search)
	{
		return SearchResult;
	}

	return MakeSearchResult(*Search, SearchTraceTime);
}

TArray<FPoseSearchDebuggerDatabaseCandidate> UPoseSearchDebuggerEditorSubsystem::GetSearchCandidates(
	int64 AnimInstanceId,
	int32 SearchId,
	double Time,
	int32 MaxCandidates,
	bool bIncludeDetails,
	bool bIncludeSubChannelCosts) const
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::DebuggerEditorSubsystem;

	TArray<FPoseSearchDebuggerDatabaseCandidate> Candidates;

	if (SearchId == InvalidSearchId)
	{
		const FString Message = TEXT("[InvalidArgument:SearchId] SearchId must identify one track. See ListPoseSearchObjects.");
		RaiseError(Message);
		return Candidates;
	}

	if (!FMath::IsFinite(Time))
	{
		const FString Message = TEXT("[InvalidArgument:Time] Time must be finite.");
		RaiseError(Message);
		return Candidates;
	}

	if (MaxCandidates < 0)
	{
		const FString Message = TEXT("[InvalidArgument:MaxCandidates] MaxCandidates must not be negative.");
		RaiseError(Message);
		return Candidates;
	}

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* Session = GetAnalysisSession(RewindDebugger);
	if (!Session)
	{
		return Candidates;
	}

	const IGameplayProvider* GameplayProvider = GetGameplayProvider(*Session);
	if (!GameplayProvider)
	{
		return Candidates;
	}

	const FTraceProvider* PoseSearchProvider = GetPoseSearchProvider(*Session);
	if (!PoseSearchProvider)
	{
		return Candidates;
	}

	double TraceTime = 0.0;
	TraceServices::FFrame Frame;
	if (!FindFrame(*RewindDebugger, *Session, Time, TraceTime, Frame))
	{
		return Candidates;
	}

	// For each database entry of the search, the index of the traced pose entry of each returned candidate, in candidate order.
	TArray<TArray<int32>> CandidatePoseEntryIndices;
	TArray<FTraceMotionMatchingStateDatabaseEntry> SearchDatabaseEntries;
	{
		TraceServices::FProviderReadScopeLock GameplayProviderReadScope(*GameplayProvider);
		TraceServices::FProviderReadScopeLock PoseSearchProviderReadScope(*PoseSearchProvider);

		double SearchTraceTime = 0.0;
		const FTraceMotionMatchingStateMessage* Search = FindSearch(*PoseSearchProvider, AnimInstanceId, SearchId, Frame, TraceTime, SearchTraceTime);
		if (!Search)
		{
			return Candidates;
		}

		for (const FTraceMotionMatchingStateDatabaseEntry& DatabaseEntry : Search->DatabaseEntries)
		{
			FPoseSearchDebuggerDatabaseCandidate& Candidate = Candidates.AddDefaulted_GetRef();
			Candidate.DatabaseId = static_cast<int64>(DatabaseEntry.DatabaseId);
			if (const FObjectInfo* DatabaseInfo = GameplayProvider->FindObjectInfo(DatabaseEntry.DatabaseId))
			{
				Candidate.DatabaseName = DatabaseInfo->Name;
				Candidate.DatabasePath = DatabaseInfo->PathName;
			}

			TArray<const FTraceMotionMatchingStatePoseEntry*> SortedPoseEntries;
			SortedPoseEntries.Reserve(DatabaseEntry.PoseEntries.Num());
			for (const FTraceMotionMatchingStatePoseEntry& PoseEntry : DatabaseEntry.PoseEntries)
			{
				SortedPoseEntries.Add(&PoseEntry);
			}

			// TArray sorting dereferences pointer elements, so the predicate takes references.
			SortedPoseEntries.StableSort([](const FTraceMotionMatchingStatePoseEntry& A, const FTraceMotionMatchingStatePoseEntry& B)
			{
				return A.Cost < B.Cost;
			});

			TArray<int32>& PoseEntryIndices = CandidatePoseEntryIndices.AddDefaulted_GetRef();
			for (const FTraceMotionMatchingStatePoseEntry* PoseEntry : SortedPoseEntries)
			{
				const bool bIsWithinLimit = MaxCandidates == 0 || Candidate.CandidateCosts.Num() < MaxCandidates;
				if (!bIsWithinLimit && !EnumHasAnyFlags(PoseEntry->PoseCandidateFlags, EPoseCandidateFlags::Valid_CurrentPose | EPoseCandidateFlags::Valid_ContinuingPose))
				{
					continue;
				}

				PoseEntryIndices.Add(static_cast<int32>(PoseEntry - DatabaseEntry.PoseEntries.GetData()));

				FPoseSearchDebuggerSearchCost& CandidateCosts = Candidate.CandidateCosts.AddDefaulted_GetRef();
				CandidateCosts.PoseIndex = PoseEntry->DbPoseIdx;
				CandidateCosts.Cost = PoseEntry->Cost;
				CandidateCosts.NotifyCostAddend = PoseEntry->Cost.GetNotifyCostAddend();
				CandidateCosts.ContinuingPoseCostAddend = PoseEntry->Cost.GetContinuingPoseCostAddend();
				CandidateCosts.ContinuingInteractionCostAddend = PoseEntry->Cost.GetContinuingInteractionCostAddend();
				CandidateCosts.ContinuingContextInteractionCostAddend = PoseEntry->Cost.GetContinuingContextInteractionCostAddend();

				for (uint32 FlagBit = 1; FlagBit != 0; FlagBit <<= 1)
				{
					const EPoseCandidateFlags Flag = static_cast<EPoseCandidateFlags>(FlagBit);
					if (EnumHasAnyFlags(PoseEntry->PoseCandidateFlags, Flag))
					{
						CandidateCosts.PoseCandidateFlags.Add(LexToString(Flag));
					}
				}
			}
		}

		if (bIncludeDetails)
		{
			SearchDatabaseEntries = Search->DatabaseEntries;
		}
	}

	if (!bIncludeDetails)
	{
		return Candidates;
	}

	// The details are built after the provider locks are released: ResolveDatabaseFromId locks the gameplay provider itself,
	// and loading a database can take a long time.
	FDebuggerDatabaseRowsOptions RowsOptions;
	RowsOptions.bIncludeSubChannels = bIncludeSubChannelCosts;
	RowsOptions.LabelFormat = ELabelFormat::Full_Horizontal;
	RowsOptions.PoseEntryFilter = [&CandidatePoseEntryIndices](int32 DatabaseEntryIndex, int32 PoseEntryIndex)
	{
		return CandidatePoseEntryIndices[DatabaseEntryIndex].Contains(PoseEntryIndex);
	};

	FDebuggerDatabaseRows DatabaseRows;
	BuildDatabaseRows(SearchDatabaseEntries, RowsOptions, DatabaseRows);
	const TArray<FText> ChannelLabels = DatabaseRows.CostBreakDownData.GetLabels();

	for (const TSharedRef<FDebuggerDatabaseRowData>& Row : DatabaseRows.Rows)
	{
		FPoseSearchDebuggerDatabaseCandidate& Candidate = Candidates[Row->SourceDatabaseEntryIndex];
		const int32 CandidateIndex = CandidatePoseEntryIndices[Row->SourceDatabaseEntryIndex].IndexOfByKey(Row->SourcePoseEntryIndex);
		const UPoseSearchDatabase* Database = Row->SharedData->SourceDatabase.Get();
		if (CandidateIndex == INDEX_NONE || !Database)
		{
			continue;
		}

		if (Candidate.CandidateAssetData.IsEmpty())
		{
			Candidate.CandidateAssetData.SetNum(Candidate.CandidateCosts.Num());
			if (Row->SharedData->QueryVector.Num() != Database->Schema->SchemaCardinality)
			{
				Candidate.DetailsGaps.AddUnique(EPoseSearchDebuggerDetailsGap::SchemaChanged);
			}
		}

		FPoseSearchDebuggerCandidateAssetData& AssetData = Candidate.CandidateAssetData[CandidateIndex];
		AssetData.AssetName = Row->AssetName;
		AssetData.AssetPath = Row->AssetPath;
		AssetData.AssetIndex = Row->DbAssetIdx;
		AssetData.Frame = Row->AnimFrame;
		AssetData.Time = Row->AssetTime;
		AssetData.Percentage = Row->AnimPercentage;
		AssetData.bMirrored = Row->bMirrored;
		AssetData.bLooping = Row->bLooping;
		AssetData.BlendParameters = Row->BlendParameters;
		AssetData.PCACost = Row->PosePCACost;

		TArray<FPoseSearchDebuggerChannelCost>& ChannelCosts = Candidate.CandidateCosts[CandidateIndex].ChannelCosts;
		for (int32 LabelIndex = 0; LabelIndex < ChannelLabels.Num(); ++LabelIndex)
		{
			if (DatabaseRows.CostBreakDownData.HasSchemaChannel(LabelIndex, Database->Schema))
			{
				FPoseSearchDebuggerChannelCost& ChannelCost = ChannelCosts.AddDefaulted_GetRef();
				ChannelCost.Channel = ChannelLabels[LabelIndex].ToString();
				ChannelCost.Cost = Row->CostBreakdowns[LabelIndex];
			}
		}
	}

	for (int32 DatabaseEntryIndex = 0; DatabaseEntryIndex < Candidates.Num(); ++DatabaseEntryIndex)
	{
		FPoseSearchDebuggerDatabaseCandidate& Candidate = Candidates[DatabaseEntryIndex];
		if (Candidate.CandidateCosts.IsEmpty())
		{
			continue;
		}

		const TOptional<EAsyncBuildIndexResult>& IndexBuildResult = DatabaseRows.IndexBuildResults[DatabaseEntryIndex];
		if (!IndexBuildResult.IsSet())
		{
			Candidate.DetailsGaps.AddUnique(EPoseSearchDebuggerDetailsGap::DatabaseNotLoaded);
		}
		else if (IndexBuildResult.GetValue() == EAsyncBuildIndexResult::InProgress)
		{
			Candidate.DetailsGaps.AddUnique(EPoseSearchDebuggerDetailsGap::IndexBuilding);
		}
		else if (IndexBuildResult.GetValue() == EAsyncBuildIndexResult::Failed)
		{
			Candidate.DetailsGaps.AddUnique(EPoseSearchDebuggerDetailsGap::IndexFailed);
		}
		else
		{
			Candidate.CandidateAssetData.SetNum(Candidate.CandidateCosts.Num());
			for (const FPoseSearchDebuggerCandidateAssetData& AssetData : Candidate.CandidateAssetData)
			{
				if (AssetData.AssetIndex == INDEX_NONE)
				{
					Candidate.DetailsGaps.AddUnique(EPoseSearchDebuggerDetailsGap::PoseNotInDatabase);
					break;
				}
			}
		}
	}

	return Candidates;
}

TArray<FPoseSearchDebuggerPoseHistory> UPoseSearchDebuggerEditorSubsystem::GetPoseHistory(
	int64 AnimInstanceId,
	int32 SearchId,
	double Time,
	FName Role,
	int32 MaxEntries,
	bool bIncludeBones) const
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::DebuggerEditorSubsystem;

	TArray<FPoseSearchDebuggerPoseHistory> Results;

	if (SearchId == InvalidSearchId)
	{
		const FString Message = TEXT("[InvalidArgument:SearchId] SearchId must identify one track. See ListPoseSearchObjects.");
		RaiseError(Message);
		return Results;
	}

	if (!FMath::IsFinite(Time))
	{
		const FString Message = TEXT("[InvalidArgument:Time] Time must be finite.");
		RaiseError(Message);
		return Results;
	}

	if (MaxEntries < 0)
	{
		const FString Message = TEXT("[InvalidArgument:MaxEntries] MaxEntries must not be negative.");
		RaiseError(Message);
		return Results;
	}

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* Session = GetAnalysisSession(RewindDebugger);
	if (!Session)
	{
		return Results;
	}

	const IGameplayProvider* GameplayProvider = GetGameplayProvider(*Session);
	if (!GameplayProvider)
	{
		return Results;
	}

	const FTraceProvider* PoseSearchProvider = GetPoseSearchProvider(*Session);
	if (!PoseSearchProvider)
	{
		return Results;
	}

	double TraceTime = 0.0;
	TraceServices::FFrame Frame;
	if (!FindFrame(*RewindDebugger, *Session, Time, TraceTime, Frame))
	{
		return Results;
	}

	TraceServices::FProviderReadScopeLock GameplayProviderReadScope(*GameplayProvider);
	TraceServices::FProviderReadScopeLock PoseSearchProviderReadScope(*PoseSearchProvider);

	double SearchTraceTime = 0.0;
	const FTraceMotionMatchingStateMessage* Search = FindSearch(*PoseSearchProvider, AnimInstanceId, SearchId, Frame, TraceTime, SearchTraceTime);
	if (!Search)
	{
		return Results;
	}

	for (int32 RoleIndex = 0; RoleIndex < Search->Roles.Num(); ++RoleIndex)
	{
		if (!Role.IsNone() && Search->Roles[RoleIndex] != Role)
		{
			continue;
		}

		if (!Search->PoseHistories.IsValidIndex(RoleIndex))
		{
			continue;
		}

		FPoseSearchDebuggerPoseHistory& PoseHistory = Results.AddDefaulted_GetRef();
		PoseHistory.Role.Role = Search->Roles[RoleIndex];
		if (Search->SkeletalMeshComponentIds.IsValidIndex(RoleIndex))
		{
			const uint64 ComponentId = Search->SkeletalMeshComponentIds[RoleIndex];
			PoseHistory.Role.SkeletalMeshComponentId = static_cast<int64>(ComponentId);
			if (const FObjectInfo* ComponentInfo = GameplayProvider->FindObjectInfo(ComponentId))
			{
				PoseHistory.Role.SkeletalMeshComponentName = ComponentInfo->Name;
				PoseHistory.Role.SkeletalMeshComponentPath = ComponentInfo->PathName;
			}
		}

		const FArchivedPoseHistory& ArchivedPoseHistory = Search->PoseHistories[RoleIndex];

		if (bIncludeBones)
		{
			PoseHistory.SkeletonBoneIndices.SetNumZeroed(ArchivedPoseHistory.BoneToTransformMap.Num());
			for (const FBoneToTransformPair& BoneToTransform : ArchivedPoseHistory.BoneToTransformMap)
			{
				PoseHistory.SkeletonBoneIndices[BoneToTransform.Value] = BoneToTransform.Key;
			}
		}

		for (const FName& CurveName : ArchivedPoseHistory.CollectedCurves)
		{
			PoseHistory.CurveNames.Add(CurveName.ToString());
		}

		const int32 NumEntries = ArchivedPoseHistory.Entries.Num();
		const int32 FirstEntryIndex = MaxEntries > 0 ? FMath::Max(NumEntries - MaxEntries, 0) : 0;
		for (int32 EntryIndex = FirstEntryIndex; EntryIndex < NumEntries; ++EntryIndex)
		{
			const FPoseHistoryEntry& ArchivedEntry = ArchivedPoseHistory.Entries[EntryIndex];
			FPoseSearchDebuggerPoseHistoryEntry& Entry = PoseHistory.Entries.AddDefaulted_GetRef();
			Entry.Time = ArchivedEntry.AccumulatedSeconds;
			Entry.CurveValues = ArchivedEntry.CurveValues;

			if (bIncludeBones)
			{
				Entry.Positions = ArchivedEntry.ComponentSpacePositions;

				Entry.Rotations.Reserve(ArchivedEntry.ComponentSpaceRotations.Num());
				for (const FQuat4f& Rotation : ArchivedEntry.ComponentSpaceRotations)
				{
					Entry.Rotations.Add(FQuat(Rotation));
				}

				Entry.Scales.Reserve(ArchivedEntry.ComponentSpaceScales.Num());
				for (const FVector3f& Scale : ArchivedEntry.ComponentSpaceScales)
				{
					Entry.Scales.Add(FVector(Scale));
				}
			}
		}

		PoseHistory.Trajectory = ArchivedPoseHistory.Trajectory.Samples;
	}

	if (Results.IsEmpty() && !Role.IsNone())
	{
		const FString Message = FString::Printf(TEXT("[NotFound:Role] Track %d has no role %s. Pass None as Role to return every role."), SearchId, *Role.ToString());
		RaiseError(Message);
	}

	return Results;
}
