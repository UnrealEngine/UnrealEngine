// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyPreviewSubsystem.h"

#include "Containers/Set.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMisc.h"
#include "Recorder/TakeRecorderSubsystem.h"
#include "Relevancy/ITakeRecorderRelevancyMonitor.h"
#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "Relevancy/TakeRecorderRelevancyMonitor.h"
#include "Relevancy/TakeRecorderRelevancyRuleSet.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetActor.h"
#include "Relevancy/TakeRecorderWorldActorsRelevancyMonitor.h"
#include "Stats/Stats.h"
#include "TakeRecorderRelevantActorEmptyIncludeBehavior.h"
#include "TakeRecorderRelevantSource.h"
#include "TakeRecorderSources.h"
#include "Templates/Casts.h"
#include "Templates/Function.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/TakeSourcesTracing.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "SceneInterface.h"
#include "SceneView.h"
#endif // UE_ENABLE_DEBUG_DRAWING

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevancyPreviewSubsystem)

namespace UE::TakeRecorderRelevancyPreviewSubsystem::Private
{

static TAutoConsoleVariable<float> CVarPreviewUpdateRate(
	TEXT("TakeRecorder.Relevancy.PreviewUpdateRate"),
	10.0f,
	TEXT("Times per second relevancy previews outside a take are updated. Zero or less updates every frame."));

/** Seconds a show flag stays active after it was last seen on, so previews survive viewports that skip frames. */
static constexpr double ShowFlagActivityTimeout = 2.0;

/** Calls InFunc for every relevant source in the Take Recorder panel that has a preview. */
static void ForEachPreviewSource(const UTakeRecorderSubsystem& InTakeRecorderSubsystem, TFunctionRef<void(UTakeRecorderRelevantSource&)> InFunc)
{
	const UTakeRecorderSources* Sources = InTakeRecorderSubsystem.GetSources();
	if (!Sources)
	{
		return;
	}

	for (UTakeRecorderSource* Source : Sources->GetSources())
	{
		UTakeRecorderRelevantSource* RelevantSource = Cast<UTakeRecorderRelevantSource>(Source);
		if (::IsValid(RelevantSource) && !RelevantSource->GetPreviewShowFlagName().IsNone())
		{
			InFunc(*RelevantSource);
		}
	}
}

/** @return Relevant sources in the Take Recorder panel that have a preview. */
static TArray<UTakeRecorderRelevantSource*> GetPreviewSources(const UTakeRecorderSubsystem& InTakeRecorderSubsystem)
{
	TArray<UTakeRecorderRelevantSource*> PreviewSources;
	ForEachPreviewSource(InTakeRecorderSubsystem, [&PreviewSources](UTakeRecorderRelevantSource& InSource)
		{
			PreviewSources.Add(&InSource);
		});

	return PreviewSources;
}

} // namespace UE::TakeRecorderRelevancyPreviewSubsystem::Private

UTakeRecorderRelevancyPreviewSubsystem::~UTakeRecorderRelevancyPreviewSubsystem() = default;

bool UTakeRecorderRelevancyPreviewSubsystem::ShouldCreateSubsystem(UObject* InOuter) const
{
#if UE_ENABLE_DEBUG_DRAWING
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(InOuter);
#else
	return false;
#endif // UE_ENABLE_DEBUG_DRAWING
}

void UTakeRecorderRelevancyPreviewSubsystem::Initialize(FSubsystemCollectionBase& InCollection)
{
	Super::Initialize(InCollection);

	WatchShowFlag(UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor::ShowFlagName);

#if WITH_EDITOR
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &UTakeRecorderRelevancyPreviewSubsystem::HandleObjectsReplaced);
#endif // WITH_EDITOR

#if UE_ENABLE_DEBUG_DRAWING
	EvaluatorsDrawHandle = UDebugDrawService::Register(UTakeRecorderRelevancyEvaluator::DebugShowFlagName, FDebugDrawDelegate::CreateUObject(this, &UTakeRecorderRelevancyPreviewSubsystem::HandleEvaluatorsDraw));
#endif // UE_ENABLE_DEBUG_DRAWING
}

void UTakeRecorderRelevancyPreviewSubsystem::Deinitialize()
{
	ReleasePreviews();

#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	ObjectsReplacedHandle.Reset();
#endif // WITH_EDITOR

#if UE_ENABLE_DEBUG_DRAWING
	for (const TPair<FName, FDebugDrawerHandle>& Entry : ShowFlagHandles)
	{
		UDebugDrawService::Unregister(Entry.Value);
	}

	if (EvaluatorsDrawHandle.IsValid())
	{
		UDebugDrawService::Unregister(EvaluatorsDrawHandle);
		EvaluatorsDrawHandle.Reset();
	}
#endif // UE_ENABLE_DEBUG_DRAWING

	ShowFlagHandles.Reset();
	LastShowFlagActivity.Reset();

	Super::Deinitialize();
}

void UTakeRecorderRelevancyPreviewSubsystem::Tick(float InDeltaTime)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderRelevancyPreviewSubsystem::Tick);
	using namespace UE::TakeRecorderRelevancyPreviewSubsystem::Private;

	UTakeRecorderSubsystem* TakeRecorderSubsystem = TryGetTakeRecorderSubsystem();
	if (TakeRecorderSubsystem && TakeRecorderSubsystem->IsRecording())
	{
		ReleasePreviews();
		return;
	}

	// Watched before the activity check, as a flag that is not watched is never seen to be on and so could never start a preview.
	if (TakeRecorderSubsystem)
	{
		WatchSourceShowFlags(*TakeRecorderSubsystem);
	}

	const double Now = FPlatformTime::Seconds();
	bool bAnyShowFlagActive = false;
	for (const TPair<FName, double>& Entry : LastShowFlagActivity)
	{
		if (IsShowFlagActive(Entry.Key, Now))
		{
			bAnyShowFlagActive = true;
			break;
		}
	}

	if (!bAnyShowFlagActive)
	{
		ReleasePreviews();
		return;
	}

	TimeUntilUpdate -= InDeltaTime;
	if (TimeUntilUpdate > 0.0)
	{
		return;
	}

	const float UpdateRate = CVarPreviewUpdateRate.GetValueOnGameThread();
	TimeUntilUpdate = UpdateRate > 0.0f ? 1.0 / UpdateRate : 0.0;

	const TArray<UTakeRecorderRelevantSource*> Sources = TakeRecorderSubsystem ? GetPreviewSources(*TakeRecorderSubsystem) : TArray<UTakeRecorderRelevantSource*>();
	const uint32 Signature = ComputeSignature(Sources, Now);
	if (!bHasPreviewSignature || Signature != PreviewSignature)
	{
		RebuildPreviews(Sources, Now);
		PreviewSignature = Signature;
		bHasPreviewSignature = true;
	}

	for (const TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor>& Monitor : Previews)
	{
		Monitor->Update();
	}
}

TStatId UTakeRecorderRelevancyPreviewSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UTakeRecorderRelevancyPreviewSubsystem, STATGROUP_Tickables);
}

void UTakeRecorderRelevancyPreviewSubsystem::WatchShowFlag(FName InShowFlagName)
{
#if UE_ENABLE_DEBUG_DRAWING
	if (InShowFlagName.IsNone() || ShowFlagHandles.Contains(InShowFlagName))
	{
		return;
	}

	// An unregistered show flag name yields an invalid handle, which would never be drawn under and so would watch nothing forever.
	const FDebugDrawerHandle Handle = UDebugDrawService::Register(*InShowFlagName.ToString(), FDebugDrawDelegate::CreateUObject(this, &UTakeRecorderRelevancyPreviewSubsystem::HandleShowFlagDraw, InShowFlagName));
	if (ensureMsgf(Handle.IsValid(), TEXT("'%s' is not a registered show flag, so its relevancy cannot be previewed."), *InShowFlagName.ToString()))
	{
		ShowFlagHandles.Add(InShowFlagName, Handle);
	}
#endif // UE_ENABLE_DEBUG_DRAWING
}

void UTakeRecorderRelevancyPreviewSubsystem::WatchSourceShowFlags(const UTakeRecorderSubsystem& InTakeRecorderSubsystem)
{
	UE::TakeRecorderRelevancyPreviewSubsystem::Private::ForEachPreviewSource(InTakeRecorderSubsystem, [this](UTakeRecorderRelevantSource& InSource)
		{
			WatchShowFlag(InSource.GetPreviewShowFlagName());
		});
}

void UTakeRecorderRelevancyPreviewSubsystem::HandleShowFlagDraw(UCanvas* InCanvas, APlayerController* InPlayerController, FName InShowFlagName)
{
	if (IsDrawingThisWorld(InCanvas))
	{
		LastShowFlagActivity.Add(InShowFlagName, FPlatformTime::Seconds());
	}
}

void UTakeRecorderRelevancyPreviewSubsystem::HandleEvaluatorsDraw(UCanvas* InCanvas, APlayerController* InPlayerController)
{
	using namespace UE::TakeRecorderRelevancyPreviewSubsystem::Private;

#if UE_ENABLE_DEBUG_DRAWING
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderRelevancyPreviewSubsystem::HandleEvaluatorsDraw);

	UWorld* World = GetWorld();
	if (!World || !IsDrawingThisWorld(InCanvas))
	{
		return;
	}

	if (const UTakeRecorderSubsystem* TakeRecorderSubsystem = TryGetTakeRecorderSubsystem())
	{
		ForEachPreviewSource(*TakeRecorderSubsystem, [World](const UTakeRecorderRelevantSource& InSource)
			{
				for (const TPair<FName, FTakeRecorderRelevancyRuleSet>& Entry : InSource.GetLocalRuleSets())
				{
					for (const UTakeRecorderRelevancyEvaluator* Evaluator : Entry.Value.Evaluators)
					{
						if (::IsValid(Evaluator))
						{
							Evaluator->DrawDebug(*World);
						}
					}
				}
			});
	}
#endif // UE_ENABLE_DEBUG_DRAWING
}

bool UTakeRecorderRelevancyPreviewSubsystem::IsDrawingThisWorld(const UCanvas* InCanvas) const
{
#if UE_ENABLE_DEBUG_DRAWING
	const FSceneInterface* Scene = InCanvas && InCanvas->SceneView && InCanvas->SceneView->Family ? InCanvas->SceneView->Family->Scene : nullptr;
	return Scene && Scene->GetWorld() == GetWorld();
#else
	return false;
#endif // UE_ENABLE_DEBUG_DRAWING
}

bool UTakeRecorderRelevancyPreviewSubsystem::IsShowFlagActive(FName InShowFlagName, double InNow) const
{
	const double* LastActivity = LastShowFlagActivity.Find(InShowFlagName);
	return LastActivity && InNow - *LastActivity < UE::TakeRecorderRelevancyPreviewSubsystem::Private::ShowFlagActivityTimeout;
}

uint32 UTakeRecorderRelevancyPreviewSubsystem::ComputeSignature(TConstArrayView<UTakeRecorderRelevantSource*> InSources, double InNow) const
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderRelevancyPreviewSubsystem::ComputeSignature);
	uint32 Signature = 0;

	TArray<FName> ActiveShowFlags;
	for (const TPair<FName, double>& Entry : LastShowFlagActivity)
	{
		if (IsShowFlagActive(Entry.Key, InNow))
		{
			ActiveShowFlags.Add(Entry.Key);
		}
	}

	ActiveShowFlags.Sort(FNameLexicalLess());
	for (const FName ShowFlag : ActiveShowFlags)
	{
		Signature = HashCombineFast(Signature, GetTypeHash(ShowFlag));
	}

	for (const UTakeRecorderRelevantSource* Source : InSources)
	{
		Signature = HashCombineFast(Signature, GetTypeHash(Source));
		Signature = HashCombineFast(Signature, GetTypeHash(Source->GetPreviewRevision()));
	}

	if (UWorld* World = GetWorld())
	{
		// Sorted, as actor iteration order is not guaranteed and an order-dependent signature would rebuild the previews for nothing.
		TArray<const ATakeRecorderRelevancyRuleSetActor*> RuleSetActors;
		for (TActorIterator<ATakeRecorderRelevancyRuleSetActor> It(World); It; ++It)
		{
			RuleSetActors.Add(*It);
		}

		RuleSetActors.Sort([](const ATakeRecorderRelevancyRuleSetActor& InLeft, const ATakeRecorderRelevancyRuleSetActor& InRight)
			{
				return &InLeft < &InRight;
			});

		for (const ATakeRecorderRelevancyRuleSetActor* RuleSetActor : RuleSetActors)
		{
			Signature = HashCombineFast(Signature, GetTypeHash(RuleSetActor));
			Signature = HashCombineFast(Signature, GetTypeHash(RuleSetActor->GetRevision()));
		}
	}

	return Signature;
}

void UTakeRecorderRelevancyPreviewSubsystem::RebuildPreviews(TConstArrayView<UTakeRecorderRelevantSource*> InSources, double InNow)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderRelevancyPreviewSubsystem::RebuildPreviews);
	Previews.Reset();

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	TSet<FName> PreviewedShowFlags;
	for (UTakeRecorderRelevantSource* Source : InSources)
	{
		const FName ShowFlag = Source->GetPreviewShowFlagName();
		if (!IsShowFlagActive(ShowFlag, InNow))
		{
			continue;
		}

		if (TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor> Monitor = Source->MakePreviewMonitor(*World))
		{
			Previews.Add(MoveTemp(Monitor));
			PreviewedShowFlags.Add(ShowFlag);
		}
	}

	// Without a relevant actor source, every actor is previewed against every rule set actor in the world.
	const FName ActorsShowFlag = UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor::ShowFlagName;
	if (!IsShowFlagActive(ActorsShowFlag, InNow) || PreviewedShowFlags.Contains(ActorsShowFlag))
	{
		return;
	}

	TArray<FTakeRecorderRelevancyRuleSet> RuleSets;
	for (TActorIterator<ATakeRecorderRelevancyRuleSetActor> It(World); It; ++It)
	{
		RuleSets.Add(It->ToRuleSet());
	}

	if (RuleSets.IsEmpty())
	{
		return;
	}

	UE::TakesCore::FTakeRecorderRelevancyMonitorSettings Settings;
	Settings.CandidateClasses.Add(AActor::StaticClass());

	TUniquePtr<UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor> Monitor = MakeUnique<UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor>(Settings);
	UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor::FClassFilter ClassFilter;
	ClassFilter.EmptyIncludeBehavior = ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordEverything;
	Monitor->Initialize(*World, RuleSets, ClassFilter, ETakeRecorderRelevancyCandidateFlags::Existing | ETakeRecorderRelevancyCandidateFlags::Spawned);
	Previews.Add(MoveTemp(Monitor));
}

#if WITH_EDITOR
void UTakeRecorderRelevancyPreviewSubsystem::HandleObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap)
{
	for (const TPair<UObject*, UObject*>& Entry : InReplacementMap)
	{
		if (Cast<UTakeRecorderRelevancyEvaluator>(Entry.Value))
		{
			bHasPreviewSignature = false;
			return;
		}
	}
}
#endif // WITH_EDITOR

void UTakeRecorderRelevancyPreviewSubsystem::ReleasePreviews()
{
	Previews.Reset();
	PreviewSignature = 0;
	bHasPreviewSignature = false;
	TimeUntilUpdate = 0.0;
}

UTakeRecorderSubsystem* UTakeRecorderRelevancyPreviewSubsystem::TryGetTakeRecorderSubsystem()
{
	if (!WeakTakeRecorderSubsystem.IsValid())
	{
		WeakTakeRecorderSubsystem = GEngine ? GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>() : nullptr;
	}

	return WeakTakeRecorderSubsystem.Get();
}
