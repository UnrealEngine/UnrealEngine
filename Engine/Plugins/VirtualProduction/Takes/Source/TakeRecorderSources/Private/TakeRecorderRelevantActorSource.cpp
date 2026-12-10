// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TakeRecorderRelevantActorSource.h"

#include "Containers/ArrayView.h"
#include "GameFramework/Actor.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "LevelSequence.h"
#include "Logging/LogMacros.h"
#include "Relevancy/TakeRecorderRelevancyMonitor.h"
#include "Relevancy/TakeRecorderRelevancyRuleSet.h"
#include "Relevancy/TakeRecorderRelevantActorSourceDefaults.h"
#include "Relevancy/TakeRecorderWorldActorsRelevancyMonitor.h"
#include "TakeRecorderActorSource.h"
#include "TakeRecorderRelevantActorEmptyIncludeBehavior.h"
#include "TakeRecorderSources.h"
#include "TakeRecorderSourcesUtils.h"
#include "TakesCoreLog.h"
#include "Templates/Casts.h"
#include "Templates/Function.h"
#include "Trace/TakeSourcesTracing.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#include "Editor.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevantActorSource)

#define LOCTEXT_NAMESPACE "UTakeRecorderRelevantActorSource"

namespace UE::TakeRecorderRelevantActorSource::Private
{

/** Calls InFunc with InActor and, in editor builds, with its editor world and PIE counterparts where they exist. */
static void ForEachActorAndCounterpart(AActor* InActor, TFunctionRef<void(const AActor*)> InFunc)
{
	InFunc(InActor);

#if WITH_EDITOR
	if (const AActor* EditorActor = EditorUtilities::GetEditorWorldCounterpartActor(InActor))
	{
		InFunc(EditorActor);
	}

	if (const AActor* SimActor = EditorUtilities::GetSimWorldCounterpartActor(InActor))
	{
		InFunc(SimActor);
	}
#endif // WITH_EDITOR
}

/** @return True if InClassSet holds at least one non-null class. */
static bool ContainsValidClass(const TSet<TSubclassOf<AActor>>& InClassSet)
{
	for (const TSubclassOf<AActor>& Class : InClassSet)
	{
		if (Class)
		{
			return true;
		}
	}

	return false;
}

} // namespace UE::TakeRecorderRelevantActorSource::Private

UTakeRecorderRelevantActorSource::UTakeRecorderRelevantActorSource(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	TrackTint = FColor(167, 167, 59);
}

void UTakeRecorderRelevantActorSource::Initialize()
{
	Super::Initialize();

	if (const UTakeRecorderRelevantActorSourceDefaults* Defaults = Cast<UTakeRecorderRelevantActorSourceDefaults>(GetSourceDefaults()))
	{
		for (const TSoftClassPtr<AActor>& SoftClass : Defaults->IncludeActorClasses)
		{
			if (UClass* LoadedClass = SoftClass.LoadSynchronous())
			{
				AddIncludeActorClass(LoadedClass);
			}
		}

		for (const TSoftClassPtr<AActor>& SoftClass : Defaults->ExcludeActorClasses)
		{
			if (UClass* LoadedClass = SoftClass.LoadSynchronous())
			{
				AddExcludeActorClass(LoadedClass);
			}
		}

		EmptyIncludeBehavior = Defaults->EmptyIncludeBehavior;
		CandidateFlags = Defaults->CandidateFlags;
	}
}

TArray<UTakeRecorderSource*> UTakeRecorderRelevantActorSource::PreRecording(ULevelSequence* InSequence, FMovieSceneSequenceID InSequenceID, ULevelSequence* InRootSequence, FManifestSerializer* InManifestSerializer)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderRelevantActorSource::PreRecording);
	TArray<UTakeRecorderSource*> NewSources = Super::PreRecording(InSequence, InSequenceID, InRootSequence, InManifestSerializer);

	UTakeRecorderSources* Sources = CastChecked<UTakeRecorderSources>(GetOuter());
	TargetLevelSequence = InSequence;
	OwningSources = Sources;
	RebuildRecordedActors();

	UWorld* World = GetOwningRecordWorld();
	if (!World)
	{
		return NewSources;
	}

	const ETakeRecorderRelevancyCandidateFlags ActiveCandidateFlags = static_cast<ETakeRecorderRelevancyCandidateFlags>(CandidateFlags);
	if (ActiveCandidateFlags == ETakeRecorderRelevancyCandidateFlags::None)
	{
		UE_LOGF(LogTakesCore, Warning, "%ls: no candidate flags are set, so no actors will be recorded.", *GetPathName());
	}
	else if (!UE::TakeRecorderRelevantActorSource::Private::ContainsValidClass(IncludeActorClasses))
	{
		if (EmptyIncludeBehavior == ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordNothing)
		{
			UE_LOGF(LogTakesCore, Warning, "%ls: no actor classes are included and the empty include behavior is Record Nothing, so no actors will be recorded.", *GetPathName());
		}
		else if (bRelevantWhenNoEvaluators && !HasAnyEvaluator())
		{
			UE_LOGF(LogTakesCore, Warning, "%ls: every actor permitted by the candidate flags and excluded classes will be recorded.", *GetPathName());
		}
	}

	// This source's MakeMonitor only ever creates a world actors monitor, so the concrete type is known here.
	UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor* TypedMonitor = static_cast<UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor*>(GetRelevancyMonitor());
	if (!TypedMonitor)
	{
		return NewSources;
	}

	UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor::FClassFilter ClassFilter;
	ClassFilter.IncludeActorClasses = IncludeActorClasses;
	ClassFilter.ExcludeActorClasses = ExcludeActorClasses;
	ClassFilter.EmptyIncludeBehavior = EmptyIncludeBehavior;
	const TArray<AActor*> RelevantActors = TypedMonitor->Initialize(*World, TakeRuleSets, ClassFilter, ActiveCandidateFlags);

	// The framework adds returned sources to the sources list and starts them with every other source.
	for (AActor* Actor : RelevantActors)
	{
		if (!TakeRecorderSourcesUtils::IsActorRecordable(Actor) || IsActorAlreadyRecorded(Actor))
		{
			continue;
		}

		UTakeRecorderActorSource* ActorSource = NewObject<UTakeRecorderActorSource>(Sources, UTakeRecorderActorSource::StaticClass(), NAME_None, RF_Transactional);
		ActorSource->Initialize();
		// Setting the source actor through the function ensures internal property maps are also updated.
		ActorSource->SetSourceActor(Actor);

		NewSources.Add(ActorSource);
		SourceSet.Add(FObjectKey(Actor), *ActorSource);
		MarkActorRecorded(Actor);
	}

	return NewSources;
}

TArray<UTakeRecorderSource*> UTakeRecorderRelevantActorSource::PostRecording(ULevelSequence* InSequence, ULevelSequence* InRootSequence, const bool bCancelled)
{
	TArray<UTakeRecorderSource*> SourcesToRemove = Super::PostRecording(InSequence, InRootSequence, bCancelled);

	RecordedActors.Reset();
	TargetLevelSequence.Reset();

	return SourcesToRemove;
}

FText UTakeRecorderRelevantActorSource::GetDisplayTextImpl() const
{
	static const FText InactiveText = LOCTEXT("LabelNoRelevantActors", "Relevant Actors (Inactive)");
	if (!HasAnyEvaluator() && !bRelevantWhenNoEvaluators)
	{
		return InactiveText;
	}

	const ETakeRecorderRelevancyCandidateFlags Flags = static_cast<ETakeRecorderRelevancyCandidateFlags>(CandidateFlags);
	const bool bWithSpawned = EnumHasAnyFlags(Flags, ETakeRecorderRelevancyCandidateFlags::Spawned);
	const bool bWithExisting = EnumHasAnyFlags(Flags, ETakeRecorderRelevancyCandidateFlags::Existing);

	if (bWithSpawned && bWithExisting)
	{
		return LOCTEXT("LabelAllRelevantActors", "All Relevant Actors");
	}

	if (bWithSpawned)
	{
		return LOCTEXT("LabelSpawnedRelevantActors", "Spawned Relevant Actors");
	}

	if (bWithExisting)
	{
		return LOCTEXT("LabelExistingRelevantActors", "Existing Relevant Actors");
	}

	return InactiveText;
}

FText UTakeRecorderRelevantActorSource::GetDescriptionTextImpl() const
{
	// If the monitor is valid then we are in a recording and we can possibly be creating sources from it.
	if (IsMonitorValid())
	{
		return FText::Format(
			LOCTEXT("RecordingDescriptionFormat", "Created {0} Actor {0}|plural(one=Source,other=Sources)"),
			SourceSet.Num());
	}

	return FText::Format(
		LOCTEXT("DescriptionFormat", "{0} - {1} {1}|plural(one=rule set,other=rule sets)"),
		UEnum::GetDisplayValueAsText(RelevancyMode),
		GetNumRuleSets());
}

FText UTakeRecorderRelevantActorSource::GetWarningTextImpl() const
{
	// If the target level sequence is set, we are currently in a recording. We therefore do not want to run these checks during the recording.
	// This will mean the warning is not visible during a recording, but is a good trade off to avoid diminishing performance.
	if (TargetLevelSequence.IsValid())
	{
		return FText();
	}

	// Gather any warnings that should be displayed to the user.
	FTextBuilder Builder;
	for (const FText& Line : FindAndGatherWarnings())
	{
		Builder.AppendLine(Line);
	}
	return Builder.ToText();
}

FText UTakeRecorderRelevantActorSource::GetAddSourceDisplayTextImpl() const
{
	return LOCTEXT("TakeRecorderDisplayName", "Relevant Actors");
}

const UTakeRecorderRelevantSourceDefaults* UTakeRecorderRelevantActorSource::GetSourceDefaults() const
{
	return GetDefault<UTakeRecorderRelevantActorSourceDefaults>();
}

TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor> UTakeRecorderRelevantActorSource::MakeMonitor()
{
	TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor> Monitor = MakeUnique<UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor>(MakeMonitorSettings());
	Monitor->SetOnRelevancyChanged(UE::TakesCore::ITakeRecorderRelevancyMonitor::FOnRelevancyChanged::CreateUObject(this, &ThisClass::HandleRelevancyChanged));
	return Monitor;
}

void UTakeRecorderRelevantActorSource::GetRelevancyCandidateClasses(TArray<const UClass*>& OutClasses) const
{
	OutClasses.Add(AActor::StaticClass());
}

FName UTakeRecorderRelevantActorSource::GetPreviewShowFlagName() const
{
	return UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor::ShowFlagName;
}

TUniquePtr<UE::TakesCore::ITakeRecorderRelevancyMonitor> UTakeRecorderRelevantActorSource::MakePreviewMonitor(UWorld& InWorld)
{
	// Every change, so the preview always shows what is relevant right now.
	UE::TakesCore::FTakeRecorderRelevancyMonitorSettings Settings = MakeMonitorSettings();
	Settings.Mode = ETakeRecorderRelevancyMode::EveryChange;

	TUniquePtr<UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor> Monitor = MakeUnique<UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor>(Settings);
	UE::TakesCore::FTakeRecorderWorldActorsRelevancyMonitor::FClassFilter ClassFilter;
	ClassFilter.IncludeActorClasses = IncludeActorClasses;
	ClassFilter.ExcludeActorClasses = ExcludeActorClasses;
	ClassFilter.EmptyIncludeBehavior = EmptyIncludeBehavior;
	Monitor->Initialize(InWorld, GatherRuleSets(&InWorld), ClassFilter, static_cast<ETakeRecorderRelevancyCandidateFlags>(CandidateFlags));
	return Monitor;
}

TArray<FText> UTakeRecorderRelevantActorSource::FindAndGatherWarnings() const
{
	TArray<FText> Warnings;

	if (OverlapsClassAndFlagsWithOtherSource())
	{
		Warnings.Add(LOCTEXT("OverlappingClassAndModeWarning", "The class filter and candidate flags setup of this source overlaps another Relevant Actor Source."));
	}

	if (EmptyIncludeBehavior == ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordNothing && !UE::TakeRecorderRelevantActorSource::Private::ContainsValidClass(IncludeActorClasses))
	{
		Warnings.Add(LOCTEXT("EmptyIncludeRecordsNothingWarning", "No actor classes are included and the empty include behavior is Record Nothing, so this source records nothing."));
	}

	Warnings.Append(GatherRuleSetWarnings());

	return Warnings;
}

bool UTakeRecorderRelevantActorSource::OverlapsClassAndFlagsWithOtherSource() const
{
	// Soft return - this runs from the details panel, which can ask a source that no UTakeRecorderSources owns.
	const UTakeRecorderSources* Sources = Cast<UTakeRecorderSources>(GetOuter());
	if (!Sources)
	{
		return false;
	}

	// A source excludes a class if the class is, or derives from, any of its excluded classes
	auto IsExcluded = [](const UTakeRecorderRelevantActorSource& InSource, const UClass* InClass)
	{
		for (const TSubclassOf<AActor>& ExcludeClass : InSource.ExcludeActorClasses)
		{
			if (InClass->IsChildOf(ExcludeClass.Get()))
			{
				return true;
			}
		}
		return false;
	};

	// An empty include set accepts every actor class when the behavior is Record Everything, and none when it is Record Nothing
	const TSet<TSubclassOf<AActor>> AllActors = { AActor::StaticClass() };
	const TSet<TSubclassOf<AActor>> NoActors;
	auto GetEffectiveIncludes = [&AllActors, &NoActors](const UTakeRecorderRelevantActorSource& InSource) -> const TSet<TSubclassOf<AActor>>&
	{
		if (!InSource.IncludeActorClasses.IsEmpty())
		{
			return InSource.IncludeActorClasses;
		}

		return InSource.EmptyIncludeBehavior == ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordEverything ? AllActors : NoActors;
	};
	const TSet<TSubclassOf<AActor>>& ThisIncludes = GetEffectiveIncludes(*this);

	for (UTakeRecorderSource* Source : Sources->GetSources())
	{
		const UTakeRecorderRelevantActorSource* RelevantSource = Cast<UTakeRecorderRelevantActorSource>(Source);
		if (!RelevantSource || RelevantSource == this)
		{
			continue;
		}

		// Both sources must consider at least one common kind of candidate
		if ((CandidateFlags & RelevantSource->CandidateFlags) == 0)
		{
			continue;
		}

		const TSet<TSubclassOf<AActor>>& OtherIncludes = GetEffectiveIncludes(*RelevantSource);

		for (const TSubclassOf<AActor>& ThisClass : ThisIncludes)
		{
			for (const TSubclassOf<AActor>& OtherClass : OtherIncludes)
			{
				if (!*ThisClass || !*OtherClass)
				{
					continue;
				}

				// Of two related include classes, the derived one is the set of actors both accept
				const UClass* CommonClass = nullptr;
				if (ThisClass->IsChildOf(OtherClass.Get()))
				{
					CommonClass = ThisClass.Get();
				}
				else if (OtherClass->IsChildOf(ThisClass.Get()))
				{
					CommonClass = OtherClass.Get();
				}

				if (CommonClass && !IsExcluded(*this, CommonClass) && !IsExcluded(*RelevantSource, CommonClass))
				{
					return true;
				}
			}
		}
	}

	return false;
}

void UTakeRecorderRelevantActorSource::HandleRelevancyChanged(FObjectKey InCandidateKey, UObject* InCandidate, UE::TakesCore::ITakeRecorderRelevancyMonitor::ERelevancyChangeType InChangeType)
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderRelevantActorSource::HandleRelevancyChanged);
	// The candidate may already have been collected, so only its key is used until a new source is needed.
	if (SourceSet.ApplyRelevancyChange(InCandidateKey, InChangeType) != UE::TakesCore::ETakeRecorderRelevancyApplyResult::NoSource)
	{
		return;
	}

	if (InChangeType == UE::TakesCore::ITakeRecorderRelevancyMonitor::ERelevancyChangeType::BecameIrrelevant)
	{
		return;
	}

	AActor* Actor = Cast<AActor>(InCandidate);
	UTakeRecorderSources* Sources = OwningSources.Get();
	if (!Actor || !Sources || !TakeRecorderSourcesUtils::IsActorRecordable(Actor) || IsActorAlreadyRecorded(Actor))
	{
		return;
	}

	const uint32 SourcesSerialBeforeAdd = Sources->GetSourcesSerialNumber();
	if (UTakeRecorderActorSource* ActorSource = TakeRecorderSourcesUtils::StartRecordingActorDuringSession(Actor, TargetLevelSequence.Get()))
	{
		SourceSet.Add(InCandidateKey, *ActorSource);
		MarkActorRecorded(Actor);

		// Adding one source advances the serial by exactly one. Any further change means other sources were added as well,
		// so RecordedActors is left to rebuild on the next check.
		if (Sources->GetSourcesSerialNumber() == SourcesSerialBeforeAdd + 1)
		{
			CachedSourcesSerial = Sources->GetSourcesSerialNumber();
		}
	}
}

bool UTakeRecorderRelevantActorSource::IsActorAlreadyRecorded(AActor* InActor)
{
	const UTakeRecorderSources* Sources = OwningSources.Get();
	if (!Sources)
	{
		return false;
	}

	if (Sources->GetSourcesSerialNumber() != CachedSourcesSerial)
	{
		RebuildRecordedActors();
	}

	bool bIsRecorded = false;
	UE::TakeRecorderRelevantActorSource::Private::ForEachActorAndCounterpart(InActor, [this, &bIsRecorded](const AActor* InCandidate)
		{
			bIsRecorded = bIsRecorded || RecordedActors.Contains(FObjectKey(InCandidate));
		});

	return bIsRecorded;
}

void UTakeRecorderRelevantActorSource::MarkActorRecorded(AActor* InActor)
{
	UE::TakeRecorderRelevantActorSource::Private::ForEachActorAndCounterpart(InActor, [this](const AActor* InRecordedActor)
		{
			RecordedActors.Add(FObjectKey(InRecordedActor));
		});
}

void UTakeRecorderRelevantActorSource::RebuildRecordedActors()
{
	UE_SCOPED_TAKESOURCES_TRACE(UTakeRecorderRelevantActorSource::RebuildRecordedActors);
	RecordedActors.Reset();

	const UTakeRecorderSources* Sources = OwningSources.Get();
	if (!Sources)
	{
		return;
	}

	for (const UTakeRecorderSource* Source : Sources->GetSources())
	{
		const UTakeRecorderActorSource* ActorSource = Cast<UTakeRecorderActorSource>(Source);
		if (!ActorSource)
		{
			continue;
		}

		if (AActor* Target = ActorSource->Target.Get())
		{
			UE::TakeRecorderRelevantActorSource::Private::ForEachActorAndCounterpart(Target, [this](const AActor* InRecordedActor)
				{
					RecordedActors.Add(FObjectKey(InRecordedActor));
				});
		}
	}

	CachedSourcesSerial = Sources->GetSourcesSerialNumber();
}

#undef LOCTEXT_NAMESPACE // "UTakeRecorderRelevantActorSource"
