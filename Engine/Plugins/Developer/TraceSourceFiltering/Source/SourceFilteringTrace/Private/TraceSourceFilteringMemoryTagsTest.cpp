// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "DataSourceFilterSet.h"
#include "EmptySourceFilter.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/LowLevelMemTracker.h"
#include "PreviewScene.h"
#include "ProfilingDebugging/MemoryTrace.h"
#include "ProfilingDebugging/TagTrace.h"
#include "SourceFilterCollection.h"
#include "SourceFilterManager.h"
#include "SourceFilterSetup.h"
#include "SourceFilterTrace.h"
#include "Trace/Trace.h"
#include "TraceFilter.h"
#include "TraceSourceFiltering.h"
#include "TraceWorldFiltering.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if SOURCE_FILTER_TRACE_ENABLED && ENABLE_LOW_LEVEL_MEM_TRACKER

namespace UE::TraceSourceFiltering::Tests
{
	static const UE::LLMPrivate::FTagData* GetSourceFilteringTraceTagData()
	{
		LLM_SCOPE_BYNAME("Debug/Profiling");
		return FLowLevelMemTracker::Get().GetActiveTagData(ELLMTracker::Default);
	}

	static int64 GetTagAmount(const UE::LLMPrivate::FTagData* TagData)
	{
		// LLM folds per-thread allocation deltas into the tag totals only when it ticks.
		FLowLevelMemTracker::Get().Tick();
		return FLowLevelMemTracker::Get().GetTagAmountForTracker(ELLMTracker::Default, TagData);
	}

	static FString GetTagDisplayName(const UE::LLMPrivate::FTagData* TagData)
	{
		return TagData ? FLowLevelMemTracker::Get().GetTagDisplayPathName(TagData) : FString(TEXT("Untagged"));
	}

	static bool IsMemoryTraceTaggingAllocations()
	{
#if UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
		return UE_TRACE_CHANNELEXPR_IS_ENABLED(MemAllocChannel);
#else
		return false;
#endif
	}

	// Memory Insights reads the memory trace tag and LLM reads its own tag. LLM_SCOPE_BYNAME sets both, so check both.
	class FBroadcastTagObserver
	{
	public:
		explicit FBroadcastTagObserver(const UE::LLMPrivate::FTagData* InExpectedTag)
			: ExpectedTag(InExpectedTag)
			, bCheckLLMTag(FLowLevelMemTracker::IsEnabled())
			, bCheckTraceTag(IsMemoryTraceTaggingAllocations())
		{
#if UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
			ExpectedTraceTag = MemoryTrace_AnnounceFNameTag(FName("Debug/Profiling"));
#endif
		}

		// Runs inside the observed entry points, so it must not allocate: anything it allocates counts towards the measured tag.
		void OnBroadcast()
		{
			++NumBroadcasts;

			if (bCheckLLMTag)
			{
				const UE::LLMPrivate::FTagData* ActiveTag = FLowLevelMemTracker::Get().GetActiveTagData(ELLMTracker::Default);
				if (ActiveTag != ExpectedTag)
				{
					if (NumMistaggedBroadcasts == 0)
					{
						FirstMistaggedTag = ActiveTag;
					}
					++NumMistaggedBroadcasts;
				}
			}

#if UE_MEMORY_TAGS_TRACE_ENABLED && UE_TRACE_ENABLED
			if (bCheckTraceTag)
			{
				const int32 ActiveTraceTag = MemoryTrace_GetActiveTag();
				if (ActiveTraceTag != ExpectedTraceTag)
				{
					if (NumMistaggedTraceBroadcasts == 0)
					{
						FirstMistaggedTraceTag = ActiveTraceTag;
					}
					++NumMistaggedTraceBroadcasts;
				}
			}
#endif
		}

		void Reset()
		{
			NumBroadcasts = 0;
			NumMistaggedBroadcasts = 0;
			FirstMistaggedTag = nullptr;
			NumMistaggedTraceBroadcasts = 0;
			FirstMistaggedTraceTag = 0;
		}

		void TestBroadcasts(FAutomationTestBase& Test, const TCHAR* Activity) const
		{
			Test.TestTrue(FString::Printf(TEXT("Listeners are notified while %s"), Activity), NumBroadcasts > 0);

			if (bCheckLLMTag)
			{
				Test.TestEqual(FString::Printf(TEXT("LLM memory tag active while %s (first mismatch '%s')"),
					Activity, *GetTagDisplayName(FirstMistaggedTag)), NumMistaggedBroadcasts, 0);
			}

			if (bCheckTraceTag)
			{
				Test.TestEqual(FString::Printf(TEXT("Memory trace tag active while %s (first mismatch %d, expected %d)"),
					Activity, FirstMistaggedTraceTag, ExpectedTraceTag), NumMistaggedTraceBroadcasts, 0);
			}
		}

	private:
		const UE::LLMPrivate::FTagData* ExpectedTag = nullptr;
		const UE::LLMPrivate::FTagData* FirstMistaggedTag = nullptr;
		int32 ExpectedTraceTag = 0;
		int32 FirstMistaggedTraceTag = 0;
		int32 NumBroadcasts = 0;
		int32 NumMistaggedBroadcasts = 0;
		int32 NumMistaggedTraceBroadcasts = 0;
		bool bCheckLLMTag = false;
		bool bCheckTraceTag = false;
	};

	static bool CanObserveMemoryTags(FAutomationTestBase& Test)
	{
		if (!FLowLevelMemTracker::IsEnabled() && !IsMemoryTraceTaggingAllocations())
		{
			Test.AddInfo(TEXT("Skipped: LLM and memory tracing are both disabled. Run with -llm or -trace=memory to validate the SourceFilteringTrace memory tag scopes."));
			return false;
		}
		return true;
	}

	static bool CanMeasureTagAmounts(FAutomationTestBase& Test)
	{
		if (!FLowLevelMemTracker::IsEnabled())
		{
			Test.AddInfo(TEXT("Skipped: LLM is disabled. Run with -llm to validate the memory attributed to the SourceFilteringTrace memory tag."));
			return false;
		}
		return true;
	}

	static FPreviewScene* CreatePreviewScene()
	{
		FPreviewScene::ConstructionValues ConstructionValues;
		ConstructionValues.bTransactional = false;
		return new FPreviewScene(ConstructionValues);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceSourceFilteringMemoryTagsWorldFilteringTest, "System.Insights.TraceSourceFiltering.MemoryTags.WorldFiltering",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FTraceSourceFilteringMemoryTagsWorldFilteringTest::RunTest(const FString& Parameters)
{
	using namespace UE::TraceSourceFiltering::Tests;

	if (!CanObserveMemoryTags(*this))
	{
		return true;
	}

	const bool bMeasureTagAmounts = CanMeasureTagAmounts(*this);
	const UE::LLMPrivate::FTagData* ExpectedTag = GetSourceFilteringTraceTagData();

	// FTraceWorldFiltering broadcasts OnFilterStateChanged from inside its entry points.
	// The listener therefore sees the memory tag those entry points run under.
	FBroadcastTagObserver Observer(ExpectedTag);
	const FDelegateHandle BroadcastHandle = FTraceWorldFiltering::OnFilterStateChanged().AddRaw(
		&Observer, &FBroadcastTagObserver::OnBroadcast);

	const int64 AmountBeforeWorldInit = bMeasureTagAmounts ? GetTagAmount(ExpectedTag) : 0;

	FPreviewScene* PreviewScene = nullptr;
	{
		// Engine callers such as world creation run without a memory tag.
		// Clearing the tag reproduces that, so only the module's own scopes can tag its allocations.
		LLM_SCOPE_CLEAR();
		PreviewScene = CreatePreviewScene();
	}

	const int64 AmountAfterWorldInit = bMeasureTagAmounts ? GetTagAmount(ExpectedTag) : 0;
	const int64 WorldInitDelta = AmountAfterWorldInit - AmountBeforeWorldInit;
	UWorld* World = PreviewScene->GetWorld();

	TestNotNull(TEXT("A source filter manager is created for the new world"),
		FTraceWorldFiltering::GetWorldSourceFilterManager(World));
	Observer.TestBroadcasts(*this, TEXT("initializing world filtering"));
	if (bMeasureTagAmounts)
	{
		TestTrue(FString::Printf(TEXT("Memory attributed to '%s' grows by the per-world filter manager (grew by %lld bytes, expected at least %d)"),
			*GetTagDisplayName(ExpectedTag), WorldInitDelta, static_cast<int32>(sizeof(FSourceFilterManager))),
			WorldInitDelta >= static_cast<int64>(sizeof(FSourceFilterManager)));
	}

	Observer.Reset();
	{
		LLM_SCOPE_CLEAR();
		const EWorldType::Type WorldType = World->WorldType;
		FTraceWorldFiltering::SetStateByWorldType(WorldType, FTraceWorldFiltering::IsWorldTypeTraceable(WorldType));
	}
	Observer.TestBroadcasts(*this, TEXT("changing the world type filter state"));

	Observer.Reset();
	{
		LLM_SCOPE_CLEAR();
		const ENetMode NetMode = World->GetNetMode();
		FTraceWorldFiltering::SetStateByWorldNetMode(NetMode, FTraceWorldFiltering::IsWorldNetModeTraceable(NetMode));
	}
	Observer.TestBroadcasts(*this, TEXT("changing the world net mode filter state"));

	Observer.Reset();
	{
		LLM_SCOPE_CLEAR();
		FTraceWorldFiltering::SetWorldState(World, CAN_TRACE_OBJECT(World));
	}
	Observer.TestBroadcasts(*this, TEXT("changing the filter state of a single world"));

	FTraceWorldFiltering::OnFilterStateChanged().Remove(BroadcastHandle);
	delete PreviewScene;

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceSourceFilteringMemoryTagsTraceIdMapsTest, "System.Insights.TraceSourceFiltering.MemoryTags.TraceIdMaps",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FTraceSourceFilteringMemoryTagsTraceIdMapsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TraceSourceFiltering::Tests;

	if (!CanMeasureTagAmounts(*this))
	{
		return true;
	}

	const UE::LLMPrivate::FTagData* ExpectedTag = GetSourceFilteringTraceTagData();

	// Enough new entries to make the session-lifetime id maps reallocate, whatever slack they already have.
	constexpr int32 NumObjects = 256;
	TArray<UEmptySourceFilter*> Filters;
	TArray<UDataSourceFilterSet*> FilterSets;
	for (int32 Index = 0; Index < NumObjects; ++Index)
	{
		Filters.Add(NewObject<UEmptySourceFilter>(GetTransientPackage()));
		FilterSets.Add(NewObject<UDataSourceFilterSet>(GetTransientPackage()));
	}

	const int64 AmountBeforeInstances = GetTagAmount(ExpectedTag);
	{
		LLM_SCOPE_CLEAR();
		for (const UEmptySourceFilter* Filter : Filters)
		{
			FSourceFilterTrace::OutputInstance(Filter);
		}
	}
	const int64 InstancesDelta = GetTagAmount(ExpectedTag) - AmountBeforeInstances;
	TestTrue(FString::Printf(TEXT("Memory attributed to '%s' grows when filter instances are traced (grew by %lld bytes)"),
		*GetTagDisplayName(ExpectedTag), InstancesDelta), InstancesDelta > 0);

	const int64 AmountBeforeSets = GetTagAmount(ExpectedTag);
	{
		LLM_SCOPE_CLEAR();
		for (const UDataSourceFilterSet* FilterSet : FilterSets)
		{
			FSourceFilterTrace::OutputSet(FilterSet);
		}
	}
	const int64 SetsDelta = GetTagAmount(ExpectedTag) - AmountBeforeSets;
	TestTrue(FString::Printf(TEXT("Memory attributed to '%s' grows when filter sets are traced (grew by %lld bytes)"),
		*GetTagDisplayName(ExpectedTag), SetsDelta), SetsDelta > 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceSourceFilteringMemoryTagsFilterSetupTest, "System.Insights.TraceSourceFiltering.MemoryTags.FilterSetup",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FTraceSourceFilteringMemoryTagsFilterSetupTest::RunTest(const FString& Parameters)
{
	using namespace UE::TraceSourceFiltering::Tests;

	if (!CanObserveMemoryTags(*this))
	{
		return true;
	}

	USourceFilterCollection* FilterCollection = FTraceSourceFiltering::Get().GetFilterCollection();
	FSourceFilterSetup& FilterSetup = FSourceFilterSetup::GetFilterSetup();

	// FSourceFilterSetup broadcasts GetFilterSetupUpdated from inside OnSourceFiltersUpdated, after it rebuilt its filter data.
	FBroadcastTagObserver Observer(GetSourceFilteringTraceTagData());
	const FDelegateHandle BroadcastHandle = FilterSetup.GetFilterSetupUpdated().AddRaw(&Observer, &FBroadcastTagObserver::OnBroadcast);

	UDataSourceFilter* Filter = nullptr;
	{
		LLM_SCOPE_CLEAR();
		Filter = FilterCollection->AddFilterOfClass(UEmptySourceFilter::StaticClass());
	}
	Observer.TestBroadcasts(*this, TEXT("adding a filter"));

	Observer.Reset();
	{
		LLM_SCOPE_CLEAR();
		FilterCollection->RemoveFilter(Filter);
	}
	Observer.TestBroadcasts(*this, TEXT("removing a filter"));

	FilterSetup.GetFilterSetupUpdated().Remove(BroadcastHandle);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceSourceFilteringMemoryTagsRemoteCommandsTest, "System.Insights.TraceSourceFiltering.MemoryTags.RemoteCommands",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FTraceSourceFilteringMemoryTagsRemoteCommandsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TraceSourceFiltering::Tests;

	if (!CanObserveMemoryTags(*this))
	{
		return true;
	}

	FBroadcastTagObserver Observer(GetSourceFilteringTraceTagData());
	const FDelegateHandle BroadcastHandle = FTraceWorldFiltering::OnFilterStateChanged().AddRaw(&Observer, &FBroadcastTagObserver::OnBroadcast);

	{
		// Remote commands arrive from the trace connection, which provides no memory tag.
		LLM_SCOPE_CLEAR();
		const ENetMode NetMode = NM_Standalone;
		const bool bState = FTraceWorldFiltering::IsWorldNetModeTraceable(NetMode);
		FTraceSourceFiltering::Get().ProcessRemoteCommand(TEXT("SetWorldNetModeFilterState"),
			{ FString::FromInt(static_cast<int32>(NetMode)), FString::FromInt(bState ? 1 : 0) });
	}
	Observer.TestBroadcasts(*this, TEXT("processing a remote filter command"));

	FTraceWorldFiltering::OnFilterStateChanged().Remove(BroadcastHandle);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceSourceFilteringMemoryTagsActorFilteringTest, "System.Insights.TraceSourceFiltering.MemoryTags.ActorFiltering",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FTraceSourceFilteringMemoryTagsActorFilteringTest::RunTest(const FString& Parameters)
{
	using namespace UE::TraceSourceFiltering::Tests;

	if (!CanMeasureTagAmounts(*this))
	{
		return true;
	}

	const UE::LLMPrivate::FTagData* ExpectedTag = GetSourceFilteringTraceTagData();
	USourceFilterCollection* FilterCollection = FTraceSourceFiltering::Get().GetFilterCollection();

	FPreviewScene* PreviewScene = CreatePreviewScene();
	UWorld* World = PreviewScene->GetWorld();
	MARK_OBJECT_TRACEABLE(World);

	// Configuration is protected and has no setter, so set the spawn-only flag through reflection.
	UEmptySourceFilter* SpawnFilter = NewObject<UEmptySourceFilter>(FilterCollection);
	const FStructProperty* ConfigurationProperty = CastFieldChecked<FStructProperty>(
		UDataSourceFilter::StaticClass()->FindPropertyByName(FName("Configuration")));
	const FBoolProperty* SpawnOnlyProperty = CastFieldChecked<FBoolProperty>(
		ConfigurationProperty->Struct->FindPropertyByName(FName("bOnlyApplyDuringActorSpawn")));
	SpawnOnlyProperty->SetPropertyValue_InContainer(ConfigurationProperty->ContainerPtrToValuePtr<void>(SpawnFilter), true);
	FilterCollection->AddFilter(SpawnFilter);

	// Enough spawns to make the manager's spawn filter result sets reallocate.
	constexpr int32 NumActors = 64;
	const int64 AmountBeforeSpawn = GetTagAmount(ExpectedTag);
	{
		// Actor spawning provides no memory tag of its own for the spawn callbacks.
		LLM_SCOPE_CLEAR();
		for (int32 Index = 0; Index < NumActors; ++Index)
		{
			World->SpawnActor<AActor>();
		}
	}
	const int64 SpawnDelta = GetTagAmount(ExpectedTag) - AmountBeforeSpawn;
	TestTrue(FString::Printf(TEXT("Memory attributed to '%s' grows when spawn filters run on new actors (grew by %lld bytes)"),
		*GetTagDisplayName(ExpectedTag), SpawnDelta), SpawnDelta > 0);

	// A regular filter makes the manager register its tick functions, which set up the per-frame data and the async filter tasks.
	UDataSourceFilter* TickFilter = FilterCollection->AddFilterOfClass(UEmptySourceFilter::StaticClass());

	const int64 AmountBeforeTick = GetTagAmount(ExpectedTag);
	{
		// The tick task manager runs tick functions without a memory tag.
		LLM_SCOPE_CLEAR();
		World->Tick(LEVELTICK_All, 1.0f / 60.0f);
	}
	const int64 TickDelta = GetTagAmount(ExpectedTag) - AmountBeforeTick;
	TestTrue(FString::Printf(TEXT("Memory attributed to '%s' grows when the filter tick sets up the per-frame data (grew by %lld bytes)"),
		*GetTagDisplayName(ExpectedTag), TickDelta), TickDelta > 0);

	// Removing the filters waits for the async filter tasks to finish.
	FilterCollection->RemoveFilter(TickFilter);
	FilterCollection->RemoveFilter(SpawnFilter);
	delete PreviewScene;

	return true;
}

#endif // SOURCE_FILTER_TRACE_ENABLED && ENABLE_LOW_LEVEL_MEM_TRACKER

#endif // WITH_AUTOMATION_TESTS
