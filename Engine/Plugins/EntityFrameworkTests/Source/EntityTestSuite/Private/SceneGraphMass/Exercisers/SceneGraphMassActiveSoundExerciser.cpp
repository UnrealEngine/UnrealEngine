// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"

#if !UE_BUILD_SHIPPING

#include "Assets/AssetTypes.h"
#include "Audio/MassEngineActiveSoundFragments.h"
#include "Components/AudioComponent.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Mass/EntityView.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/NotNull.h"
#include "SceneGraphMassCVarNames.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "Sound/SoundBase.h"
#include "SoundComponent.h"
#include "Templates/UniquePtr.h"
#include "TransformEntityComponent.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

/**
 * Debug harness for the SceneGraph sound_component presentations: Mass active sound fragments, ownerless UAudioComponent and proxy actor.
 * Everything here is meant to be heard: run it in PIE or -game with speakers on, and read the log to know what each step should sound like.
 *
 * SceneGraph.Mass.Test.ActiveSound.Start [SoundAssetPath=/Engine/EngineSounds/1kSineTonePing.1kSineTonePing] [Count=1] [RadiusCm=300] [RadPerSec=0] [AutoPlay=1]
 *   spawns Count sound entities on a ring around the player pawn (or the origin without one), each with a transform_component and a sound_component
 *   playing the given asset, and reports which presentation each one took.
 *   RadPerSec orbits the entities every frame, so a spatialized sound audibly pans: TransformChanged into the Mass update pass,
 *   the UpdateTransform connector on the component paths.
 *   The default asset is a short one-shot ping, enough to hear Play; a looping asset is what makes Stop, Disable and the restart audible.
 * SceneGraph.Mass.Test.ActiveSound.Play | StopSound | Enable | Disable
 *   the Verse playable and enableable interface on every spawned sound.
 * SceneGraph.Mass.Test.ActiveSound.SetSound <SoundAssetPath>
 *   swaps the asset; a playing sound keeps playing the old one and the next Play starts the new one, on both presentations.
 * SceneGraph.Mass.Test.ActiveSound.SetParameter <Name> <FloatValue> and SceneGraph.Mass.Test.ActiveSound.Trigger <Name>
 *   a MetaSound float input and a MetaSound trigger, for an asset that declares them.
 * SceneGraph.Mass.Test.ActiveSound.RemoveComponent
 *   removes the sound_component while the entity stays: the sound stops and the entity loses its audio fragments.
 * SceneGraph.Mass.Test.ActiveSound.Script
 *   runs a timed sequence of the calls above, logging at each step what should be heard; needs a looping asset to be meaningful.
 * SceneGraph.Mass.Test.ActiveSound.Churn [Count=100] [Cycles=20] [FramesBetween=2] [QuitWhenDone=0]
 *   spawns and removes Count sound entities per cycle and logs the spawn call, remove call and per-frame costs at the end,
 *   for a presentation A/B: run once with SceneGraph.Mass.Audio.Enabled on, once off, and once with SceneGraph.Mass.Audio.Debug.ForceProxyActor for the actor cost.
 * SceneGraph.Mass.Test.ActiveSound.Status
 *   logs the presentation and the Mass fragments of every spawned sound.
 * SceneGraph.Mass.Test.ActiveSound.Stop
 *   despawns the entities.
 *
 * A sound picks its presentation when it initializes, so set SceneGraph.Mass.Audio.Enabled BEFORE Start, and run Start once per value to A/B the two.
 * An editor world always keeps the proxy actor.
 */
namespace UE::SceneGraph::ActiveSoundExerciser
{
DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphActiveSoundExerciser, Log, All);

static constexpr int32 DefaultSoundCount = 1;
static constexpr int32 MaxSoundCount = 256;
static constexpr double DefaultRingRadiusCm = 300.0;
static constexpr double MaxRingRadiusCm = 100000.0;
static constexpr double MaxAngularSpeedRadPerSec = 100.0;
/** Ear height, roughly, so a spatialized sound sits level with the listener rather than under its feet. */
static constexpr double SoundHeightCm = 100.0;

/** Engine asset every project has: a short sine ping, audible on any output. */
static const TCHAR* DefaultSoundAssetPath = TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing");

/** What presents one spawned sound, read back from the component after it entered the scene. */
enum class EPresentation : uint8
{
	None,
	Mass,
	OwnerlessAudioComponent,
	ProxyActor,
};

static const TCHAR* LexToString(const EPresentation Presentation)
{
	switch (Presentation)
	{
	case EPresentation::Mass:
		return TEXT("Mass active sound fragments");
	case EPresentation::OwnerlessAudioComponent:
		return TEXT("ownerless UAudioComponent");
	case EPresentation::ProxyActor:
		return TEXT("proxy actor UAudioComponent");
	default:
		return TEXT("nothing");
	}
}

struct FDrivenSound
{
	TWeakObjectPtr<verse::entity> Entity;
	TWeakObjectPtr<verse::sound_component> Sound;
	TWeakObjectPtr<verse::transform_component> Transform;
	double PhaseRad = 0.0;
};

/** One timed call of the scripted sequence, with what the listener should hear once it ran. */
struct FScriptStep
{
	double AtSeconds = 0.0;
	const TCHAR* Call = nullptr;
	const TCHAR* Expectation = nullptr;
	void (*Action)(verse::sound_component&) = nullptr;
};

/** Running min / avg / max of one timed cost, in milliseconds. */
struct FCostStats
{
	double TotalMs = 0.0;
	double MinMs = TNumericLimits<double>::Max();
	double MaxMs = 0.0;
	int32 Samples = 0;

	void Add(const double Ms)
	{
		TotalMs += Ms;
		MinMs = FMath::Min(MinMs, Ms);
		MaxMs = FMath::Max(MaxMs, Ms);
		++Samples;
	}

	double AverageMs() const
	{
		return Samples > 0 ? TotalMs / Samples : 0.0;
	}

	FString ToString() const
	{
		return Samples > 0 ? FString::Printf(TEXT("%.3f ms avg (min %.3f, max %.3f, n=%d)"), AverageMs(), MinMs, MaxMs, Samples) : FString(TEXT("no samples"));
	}
};

/** Which kind of frame the delta reported at the next tick start belongs to. */
enum class EChurnFrame : uint8
{
	None,
	Spawn,
	Remove,
	Settle,
};

/**
 * A spawn / remove cycle of sound entities, timed for the presentation A/B.
 * The synchronous costs are the calls the game thread pays on the spot; the frame deltas add what the same frame's passes cost afterwards:
 * the Mass audio processors on one presentation, the component registration and the actor spawn on the others.
 */
struct FChurn
{
	int32 Count = 0;
	int32 CyclesRemaining = 0;
	int32 FramesBetween = 0;
	int32 FramesToWait = 0;
	bool bSpawned = false;
	bool bQuitWhenDone = false;
	EChurnFrame LastFrame = EChurnFrame::None;
	FString PresentationName;
	TArray<TWeakObjectPtr<verse::entity>> Entities;
	FCostStats SpawnCall;
	FCostStats RemoveCall;
	FCostStats SpawnFrame;
	FCostStats RemoveFrame;
	FCostStats SettleFrame;
};

struct FState
{
	TWeakObjectPtr<UWorld> World;
	TArray<FDrivenSound> Sounds;
	FString SoundAssetPath;
	TUniquePtr<FChurn> Churn;
	FVector RingCenter = FVector::ZeroVector;
	double RingRadiusCm = DefaultRingRadiusCm;
	double AngularSpeedRadPerSec = 0.0;
	double AngleRad = 0.0;
	double TimeSeconds = 0.0;
	/** The script's start time in TimeSeconds, negative while no script runs. */
	double ScriptStartSeconds = -1.0;
	int32 NextScriptStep = 0;
	/**
	 * Set by Start when it flipped SceneGraph.CreateMassEntityOverride on.
	 * The release writes it back.
	 */
	bool bEnabledCreateMassEntityOverride = false;
	FDelegateHandle TickHandle;
	FDelegateHandle WorldCleanupHandle;

	// Unbinding in the destructor also covers module unload, where a still-bound delegate would call into the unloaded DLL.
	~FState()
	{
		FWorldDelegates::OnWorldTickStart.Remove(TickHandle);
		FWorldDelegates::OnPostWorldCleanup.Remove(WorldCleanupHandle);
	}
};

static TUniquePtr<FState> GState;

/**
 * The scripted sequence.
 * Enable after Disable is where the two presentations are known to differ today: the component paths resume through UAudioComponent::Activate,
 * the Mass path waits for a Play. The expectation says so rather than picking a side.
 */
static const FScriptStep GScript[] =
{
	{ 0.0, TEXT("Play"), TEXT("the sound starts"), [](verse::sound_component& Sound) { Sound.Play(); } },
	{ 3.0, TEXT("Play"), TEXT("the sound restarts from its beginning"), [](verse::sound_component& Sound) { Sound.Play(); } },
	{ 6.0, TEXT("Stop"), TEXT("silence"), [](verse::sound_component& Sound) { Sound.Stop(); } },
	{ 8.0, TEXT("Play"), TEXT("the sound starts again"), [](verse::sound_component& Sound) { Sound.Play(); } },
	{ 11.0, TEXT("Disable"), TEXT("silence"), [](verse::sound_component& Sound) { Sound.Disable(); } },
	{ 13.0, TEXT("Enable"), TEXT("with AutoPlay off: UAudioComponent paths resume, the Mass path stays silent until Play (divergence under review); with AutoPlay on: all play"), [](verse::sound_component& Sound) { Sound.Enable(); } },
	{ 16.0, TEXT("Play"), TEXT("the sound plays on every presentation"), [](verse::sound_component& Sound) { Sound.Play(); } },
	{ 19.0, TEXT("Disable"), TEXT("silence"), [](verse::sound_component& Sound) { Sound.Disable(); } },
	{ 21.0, TEXT("Play"), TEXT("still silence: a disabled sound ignores Play"), [](verse::sound_component& Sound) { Sound.Play(); } },
	{ 23.0, TEXT("Enable"), TEXT("same as the first Enable: the component paths resume, the Mass path waits for Play"), [](verse::sound_component& Sound) { Sound.Enable(); } },
	{ 25.0, TEXT("Play"), TEXT("the sound plays"), [](verse::sound_component& Sound) { Sound.Play(); } },
	{ 28.0, TEXT("Stop"), TEXT("silence; the script is over"), [](verse::sound_component& Sound) { Sound.Stop(); } },
};

/**
 * A clamped double argument, or Default when the argument is missing or not finite.
 * "nan" and "inf" parse cleanly and would otherwise end up in entity transforms.
 */
static double ParseClampedDouble(const TArray<FString>& Args, const int32 Index, const double Default, const double Min, const double Max)
{
	if (Args.Num() <= Index)
	{
		return Default;
	}
	const double Parsed = FCString::Atod(*Args[Index]);
	return FMath::IsFinite(Parsed) ? FMath::Clamp(Parsed, Min, Max) : Default;
}

static EPresentation ReadPresentation(const FDrivenSound& Driven)
{
	const verse::sound_component* Sound = Driven.Sound.Get();
	const verse::entity* Entity = Driven.Entity.Get();
	if (Sound == nullptr || Entity == nullptr)
	{
		return EPresentation::None;
	}

	if (const UAudioComponent* AudioComponent = Sound->GetAudioComponent())
	{
		return AudioComponent->GetOwner() != nullptr ? EPresentation::ProxyActor : EPresentation::OwnerlessAudioComponent;
	}

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
	if (View.IsValid() && View.GetFragmentDataPtr<FMassActiveSoundFragment>() != nullptr)
	{
		return EPresentation::Mass;
	}
	return EPresentation::None;
}

/** The Mass side of one sound as a log line: play state and epoch from the authored fragment, or why there is none. */
static FString DescribeMassFragments(const FDrivenSound& Driven)
{
	const verse::entity* Entity = Driven.Entity.Get();
	if (Entity == nullptr)
	{
		return TEXT("entity gone");
	}

	const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
	if (!View.IsValid())
	{
		return TEXT("no Mass entity");
	}

	const FMassActiveSoundFragment* AudioFragment = View.GetFragmentDataPtr<FMassActiveSoundFragment>();
	if (AudioFragment == nullptr)
	{
		return TEXT("no audio fragments");
	}

	const FMassActiveSoundAssetsFragment* AssetsFragment = View.GetConstSharedFragmentDataPtr<FMassActiveSoundAssetsFragment>();
	return FString::Printf(TEXT("PlayState=%s PlayEpoch=%u Sound=%s Created=%s StartPending=%s")
		, AudioFragment->PlayState == EMassActiveSoundPlayState::Playing ? TEXT("Playing") : TEXT("Stopped")
		, AudioFragment->PlayEpoch
		, AssetsFragment && AssetsFragment->Sound ? *AssetsFragment->Sound->GetName() : TEXT("none")
		, View.HasTag<FMassActiveSoundCreatedTag>() ? TEXT("yes") : TEXT("no")
		, View.HasTag<FMassActiveSoundStartPendingTag>() ? TEXT("yes") : TEXT("no"));
}

static void LogStatus(FOutputDevice& OutputDevice)
{
	for (int32 Index = 0; Index < GState->Sounds.Num(); ++Index)
	{
		const FDrivenSound& Driven = GState->Sounds[Index];
		OutputDevice.Logf(TEXT("SceneGraph audio [%d]: presented by %s; %s"), Index, LexToString(ReadPresentation(Driven)), *DescribeMassFragments(Driven));
	}
}

/** Applies one call to every spawned sound, so a command reads as one action on the set. */
template<typename CallType>
static void ForEachSound(CallType&& Call)
{
	for (const FDrivenSound& Driven : GState->Sounds)
	{
		if (verse::sound_component* Sound = Driven.Sound.Get())
		{
			Call(*Sound);
		}
	}
}

/**
 * Creates a detached entity carrying a transform and a sound playing the asset at Path.
 * Detached, so the sound is configured before the batched add initializes it and picks its presentation.
 * Constructed directly rather than through CreateEntityNative, which adds the entity to its parent on the spot:
 * that add would run the whole lifecycle once with no sound, and the churn would time it twice.
 * The Verse class is abstract and its concrete subclasses are generated per MetaSound asset, so the base is constructed here as the entity test does.
 */
static verse::entity* CreateSoundEntity(TNotNull<verse::simulation_entity*> RootEntity, const FTransform& GlobalTransform, const FString& SoundAssetPath
	, const bool bAutoPlay, FDrivenSound& OutDriven)
{
	verse::entity* Entity = NewObject<verse::entity>(RootEntity, NAME_None, RF_Transient);

	verse::transform_component* Transform = Entity->GetOrCreateComponentByType<verse::transform_component>();
	Transform->SetGlobalFTransform(GlobalTransform);

	verse::sound_component* Sound = nullptr;
	{
		FScopedAllowAbstractClassAllocation AllowAbstract;
		Sound = Entity->GetOrCreateComponentByType<verse::sound_component>();
	}

	verse::metasound* SoundAsset = NewObject<verse::metasound>(Sound, NAME_None, RF_Transient);
	SoundAsset->SetAssetPath(SoundAssetPath);
	Sound->DebugSetSoundAsset(SoundAsset);
	Sound->DebugSetAutoPlay(bAutoPlay);

	OutDriven.Entity = Entity;
	OutDriven.Sound = Sound;
	OutDriven.Transform = Transform;
	return Entity;
}

static FVector RingLocation(const double PhaseRad)
{
	const double AngleRad = PhaseRad + GState->AngleRad;
	return GState->RingCenter + FVector(GState->RingRadiusCm * FMath::Cos(AngleRad), GState->RingRadiusCm * FMath::Sin(AngleRad), SoundHeightCm);
}

/** Removes whatever churn entities are still in the scene, whether the churn finished or was cut short. */
static void RemoveChurnEntities(FChurn& Churn)
{
	for (const TWeakObjectPtr<verse::entity>& WeakEntity : Churn.Entities)
	{
		if (verse::entity* Entity = WeakEntity.Get())
		{
			Entity->RemoveFromParentNative();
		}
	}
	Churn.Entities.Reset();
}

static void FinishChurn()
{
	FChurn& Churn = *GState->Churn;
	const int32 Count = FMath::Max(Churn.Count, 1);
	UE_LOGF(LogSceneGraphActiveSoundExerciser, Display, "SceneGraph audio churn done: %d sounds per cycle via %ls."
		"\n  spawn call (create + batched add): %ls = %.1f us per sound"
		"\n  remove call (RemoveFromParentNative x N): %ls = %.1f us per sound"
		"\n  frame containing the spawn: %ls"
		"\n  frame containing the remove: %ls"
		"\n  settle frames in between: %ls"
		, Churn.Count, *Churn.PresentationName
		, *Churn.SpawnCall.ToString(), 1000.0 * Churn.SpawnCall.AverageMs() / Count
		, *Churn.RemoveCall.ToString(), 1000.0 * Churn.RemoveCall.AverageMs() / Count
		, *Churn.SpawnFrame.ToString()
		, *Churn.RemoveFrame.ToString()
		, *Churn.SettleFrame.ToString());

	const bool bQuit = Churn.bQuitWhenDone;
	RemoveChurnEntities(Churn);
	GState->Churn.Reset();
	if (bQuit)
	{
		// A clean exit, so a -tracefile trace is flushed and the world cleanup releases the harness.
		FPlatformMisc::RequestExit(/*Force*/ false);
	}
}

/**
 * One churn step per frame: spawn, wait, remove, wait.
 * DeltaSeconds at a tick start is the previous frame's duration, so it is booked against what that frame did.
 */
static void TickChurn(const float DeltaSeconds)
{
	FChurn& Churn = *GState->Churn;

	const double FrameMs = 1000.0 * DeltaSeconds;
	switch (Churn.LastFrame)
	{
	case EChurnFrame::Spawn:
		Churn.SpawnFrame.Add(FrameMs);
		break;
	case EChurnFrame::Remove:
		Churn.RemoveFrame.Add(FrameMs);
		break;
	case EChurnFrame::Settle:
		Churn.SettleFrame.Add(FrameMs);
		break;
	default:
		break;
	}
	Churn.LastFrame = EChurnFrame::Settle;

	if (Churn.FramesToWait > 0)
	{
		--Churn.FramesToWait;
		return;
	}

	verse::simulation_entity* RootEntity = GState->World.IsValid() ? ASimulationEntity::GetRootSimulationEntity(GState->World.Get()) : nullptr;
	if (RootEntity == nullptr)
	{
		FinishChurn();
		return;
	}

	if (!Churn.bSpawned)
	{
		if (Churn.CyclesRemaining <= 0)
		{
			FinishChurn();
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphAudioChurn::Spawn);
		const double StartSeconds = FPlatformTime::Seconds();

		TArray<TNotNull<verse::entity*>> EntitiesToAdd;
		EntitiesToAdd.Reserve(Churn.Count);
		for (int32 Index = 0; Index < Churn.Count; ++Index)
		{
			FDrivenSound Driven;
			Driven.PhaseRad = (UE_DOUBLE_TWO_PI * Index) / Churn.Count;
			// AutoPlay on, so every spawn also starts a sound: the churn measures the whole path a level's sounds take, not an idle entity.
			verse::entity* Entity = CreateSoundEntity(RootEntity, FTransform(RingLocation(Driven.PhaseRad)), GState->SoundAssetPath, /*bAutoPlay*/ true, Driven);
			if (Entity == nullptr)
			{
				break;
			}
			EntitiesToAdd.Add(Entity);
		}
		RootEntity->AddEntitiesNative(EntitiesToAdd);

		Churn.SpawnCall.Add(1000.0 * (FPlatformTime::Seconds() - StartSeconds));
		Churn.Entities.Reserve(EntitiesToAdd.Num());
		for (const TNotNull<verse::entity*>& Entity : EntitiesToAdd)
		{
			Churn.Entities.Add(Entity);
		}

		if (Churn.PresentationName.IsEmpty() && !EntitiesToAdd.IsEmpty())
		{
			FDrivenSound First;
			First.Entity = EntitiesToAdd[0];
			First.Sound = EntitiesToAdd[0]->GetComponentByType<verse::sound_component>();
			Churn.PresentationName = LexToString(ReadPresentation(First));
		}

		Churn.bSpawned = true;
		Churn.LastFrame = EChurnFrame::Spawn;
	}
	else
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphAudioChurn::Remove);
		const double StartSeconds = FPlatformTime::Seconds();
		RemoveChurnEntities(Churn);
		Churn.RemoveCall.Add(1000.0 * (FPlatformTime::Seconds() - StartSeconds));

		Churn.bSpawned = false;
		--Churn.CyclesRemaining;
		Churn.LastFrame = EChurnFrame::Remove;
	}
	Churn.FramesToWait = Churn.FramesBetween;
}

static void TickSounds(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
{
	if (!GState.IsValid() || World != GState->World.Get())
	{
		return;
	}

	GState->TimeSeconds += DeltaSeconds;

	if (GState->Churn.IsValid())
	{
		TickChurn(DeltaSeconds);
	}

	if (GState->ScriptStartSeconds >= 0.0)
	{
		const double ScriptSeconds = GState->TimeSeconds - GState->ScriptStartSeconds;
		while (GState->NextScriptStep < UE_ARRAY_COUNT(GScript) && ScriptSeconds >= GScript[GState->NextScriptStep].AtSeconds)
		{
			const FScriptStep& Step = GScript[GState->NextScriptStep];
			ForEachSound([&Step](verse::sound_component& Sound) { Step.Action(Sound); });
			UE_LOGF(LogSceneGraphActiveSoundExerciser, Log, "[%5.1fs] %ls -> expect: %ls", Step.AtSeconds, Step.Call, Step.Expectation);
			++GState->NextScriptStep;
		}
		if (GState->NextScriptStep >= UE_ARRAY_COUNT(GScript))
		{
			GState->ScriptStartSeconds = -1.0;
		}
	}

	if (GState->AngularSpeedRadPerSec == 0.0)
	{
		return;
	}

	GState->AngleRad += GState->AngularSpeedRadPerSec * DeltaSeconds;
	for (const FDrivenSound& Driven : GState->Sounds)
	{
		if (verse::transform_component* Transform = Driven.Transform.Get())
		{
			Transform->SetGlobalFTransform(FTransform(RingLocation(Driven.PhaseRad)));
		}
	}
}

/** Unbinds every delegate the harness owns and drops its state. Safe to call with no harness running. */
static void ReleaseState()
{
	if (!GState.IsValid())
	{
		return;
	}

	if (GState->bEnabledCreateMassEntityOverride)
	{
		if (IConsoleVariable* CreateMassEntityOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntityOverride")))
		{
			CreateMassEntityOverrideCVar->Set(false);
		}
	}

	// ~FState unbinds the delegates.
	GState.Reset();
}

static void StopHarness(FOutputDevice& OutputDevice)
{
	if (!GState.IsValid())
	{
		OutputDevice.Log(TEXT("SceneGraph audio harness is not running."));
		return;
	}

	if (GState->Churn.IsValid())
	{
		RemoveChurnEntities(*GState->Churn);
		GState->Churn.Reset();
	}

	int32 RemovedCount = 0;
	TArray<FDrivenSound> Failed;
	for (const FDrivenSound& Driven : GState->Sounds)
	{
		if (verse::entity* Entity = Driven.Entity.Get())
		{
			if (Entity->RemoveFromParentNative())
			{
				++RemovedCount;
			}
			else
			{
				Failed.Add(Driven);
			}
		}
	}

	if (Failed.IsEmpty())
	{
		OutputDevice.Logf(TEXT("SceneGraph audio harness stopped, removed %d entities."), RemovedCount);
		ReleaseState();
	}
	else
	{
		// Keep only the failures so another Stop can retry them.
		GState->Sounds = MoveTemp(Failed);
		GState->ScriptStartSeconds = -1.0;
		OutputDevice.Logf(TEXT("SceneGraph audio harness stopped, removed %d entities but %d failed to detach - run Stop again to retry those.")
			, RemovedCount, GState->Sounds.Num());
	}
}

static void StartHarness(const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
{
	if (World == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness requires a world."));
		return;
	}

	// An empty world has no simulation entity yet, so create it on demand: the harness is meant to run in one.
	USimulationEntitySubsystem* SimulationSubsystem = World->GetSubsystem<USimulationEntitySubsystem>();
	if (SimulationSubsystem == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: this world has no simulation entity subsystem, so no entity can be created in it."));
		return;
	}
	if (SimulationSubsystem->GetOrCreateSimulationEntityActor() == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: the simulation entity actor could not be created in this world."));
		return;
	}
	verse::simulation_entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (RootEntity == nullptr)
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: the simulation entity actor has no root entity."));
		return;
	}

	if (GState.IsValid())
	{
		StopHarness(OutputDevice);
		if (GState.IsValid())
		{
			OutputDevice.Logf(ELogVerbosity::Warning
				, TEXT("SceneGraph audio harness: abandoning %d entities that failed to detach; they stay in the scene untracked."), GState->Sounds.Num());
			ReleaseState();
		}
	}

	// The Mass path needs a Mass entity, so force Mass entity creation on when the project runs with it disabled.
	// Reset by ReleaseState.
	bool bEnabledCreateMassEntityOverride = false;
	if (!UE::SceneGraphAPI::Mass::IsMassEnabled())
	{
		if (IConsoleVariable* CreateMassEntityOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntityOverride")))
		{
			// Only a verified false -> true flip is owned (and later reset): a higher-priority setter silently rejects the write.
			const bool bPreviousValue = CreateMassEntityOverrideCVar->GetBool();
			CreateMassEntityOverrideCVar->Set(true);
			bEnabledCreateMassEntityOverride = !bPreviousValue && CreateMassEntityOverrideCVar->GetBool();
			OutputDevice.Log(bEnabledCreateMassEntityOverride
				? TEXT("SceneGraph audio harness: Mass entity creation was disabled; enabling SceneGraph.CreateMassEntityOverride while the harness runs.")
				: TEXT("SceneGraph audio harness: could not enable SceneGraph.CreateMassEntityOverride - it is set at a higher priority."));
		}
	}

	const IConsoleVariable* MassAudioCVar = IConsoleManager::Get().FindConsoleVariable(UE::SceneGraphConfig::MassAudioEnabledCVarName);
	const bool bMassAudioRequested = MassAudioCVar != nullptr && MassAudioCVar->GetBool();
	if (bMassAudioRequested && !World->IsGameWorld())
	{
		OutputDevice.Logf(ELogVerbosity::Warning
			, TEXT("SceneGraph audio harness: %s is true but this is not a game world, so every sound keeps its proxy actor. Run in PIE or -game.")
			, UE::SceneGraphConfig::MassAudioEnabledCVarName);
	}

	const FString SoundAssetPath = (Args.Num() > 0 && !Args[0].IsEmpty()) ? Args[0] : FString(DefaultSoundAssetPath);
	const int32 SoundCount = FMath::Clamp((Args.Num() > 1) ? FCString::Atoi(*Args[1]) : DefaultSoundCount, 1, MaxSoundCount);
	const bool bAutoPlay = (Args.Num() > 4) ? Args[4].ToBool() : true;

	GState = MakeUnique<FState>();
	GState->World = World;
	GState->SoundAssetPath = SoundAssetPath;
	GState->bEnabledCreateMassEntityOverride = bEnabledCreateMassEntityOverride;
	GState->RingRadiusCm = ParseClampedDouble(Args, 2, DefaultRingRadiusCm, 0.0, MaxRingRadiusCm);
	GState->AngularSpeedRadPerSec = ParseClampedDouble(Args, 3, 0.0, -MaxAngularSpeedRadPerSec, MaxAngularSpeedRadPerSec);
	GState->Sounds.Reserve(SoundCount);

	// Around the listener, so attenuation and panning are heard at the default radius.
	if (const APlayerController* PlayerController = World->GetFirstPlayerController())
	{
		if (const APawn* Pawn = PlayerController->GetPawn())
		{
			GState->RingCenter = Pawn->GetActorLocation();
		}
	}

	TArray<TNotNull<verse::entity*>> EntitiesToAdd;
	EntitiesToAdd.Reserve(SoundCount);
	for (int32 Index = 0; Index < SoundCount; ++Index)
	{
		FDrivenSound Driven;
		Driven.PhaseRad = (UE_DOUBLE_TWO_PI * Index) / SoundCount;
		verse::entity* Entity = CreateSoundEntity(RootEntity, FTransform(RingLocation(Driven.PhaseRad)), SoundAssetPath, bAutoPlay, Driven);
		if (Entity == nullptr)
		{
			break;
		}
		GState->Sounds.Add(Driven);
		EntitiesToAdd.Add(Entity);
	}

	// One batched add: every sound initializes and enters the scene together, the way a level's entities do.
	if (!RootEntity->AddEntitiesNative(EntitiesToAdd))
	{
		// The entities never entered the scene, so there is nothing to remove: dropping the state is the whole cleanup.
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: adding the entities to the scene failed, harness not started."));
		ReleaseState();
		return;
	}

	GState->TickHandle = FWorldDelegates::OnWorldTickStart.AddStatic(&TickSounds);

	// The harness keys off one world, so release it with that world instead of leaving the global tick binding alive when nobody runs Stop.
	GState->WorldCleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddLambda(
		[](UWorld* CleanedUpWorld, bool /*bSessionEnded*/, bool /*bCleanupResources*/)
		{
			if (GState.IsValid() && GState->World == CleanedUpWorld)
			{
				ReleaseState();
			}
		});

	int32 CountPerPresentation[4] = {};
	for (const FDrivenSound& Driven : GState->Sounds)
	{
		++CountPerPresentation[static_cast<uint8>(ReadPresentation(Driven))];
	}

	OutputDevice.Logf(TEXT("SceneGraph audio harness started: %d sounds playing '%s' on a %.0f cm ring, %.2f rad/s, AutoPlay %s;"
		" %d through Mass active sound fragments, %d through an ownerless UAudioComponent, %d through a proxy actor, %d through nothing.")
		, GState->Sounds.Num()
		, *SoundAssetPath
		, GState->RingRadiusCm
		, GState->AngularSpeedRadPerSec
		, bAutoPlay ? TEXT("on") : TEXT("off")
		, CountPerPresentation[static_cast<uint8>(EPresentation::Mass)]
		, CountPerPresentation[static_cast<uint8>(EPresentation::OwnerlessAudioComponent)]
		, CountPerPresentation[static_cast<uint8>(EPresentation::ProxyActor)]
		, CountPerPresentation[static_cast<uint8>(EPresentation::None)]);
	if (bAutoPlay)
	{
		OutputDevice.Log(TEXT("SceneGraph audio harness: AutoPlay is on, so the sound should already be audible."));
	}

	if (bMassAudioRequested && World->IsGameWorld() && CountPerPresentation[static_cast<uint8>(EPresentation::Mass)] == 0)
	{
		OutputDevice.Logf(ELogVerbosity::Error, TEXT("SceneGraph audio harness: %s is true but no sound took the Mass path; check SceneGraph.CreateMassEntity.")
			, UE::SceneGraphConfig::MassAudioEnabledCVarName);
	}
	if (GState->Sounds.Num() > 0 && GState->Sounds[0].Sound.IsValid() && GState->Sounds[0].Sound->GetSound() == nullptr)
	{
		OutputDevice.Logf(ELogVerbosity::Error, TEXT("SceneGraph audio harness: '%s' did not resolve to a USoundBase, nothing will be heard."), *SoundAssetPath);
	}
}

/** Guards the per-sound commands: each needs a running Start. */
static bool RequireRunning(FOutputDevice& OutputDevice)
{
	if (!GState.IsValid())
	{
		OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: run SceneGraph.Mass.Test.ActiveSound.Start first."));
		return false;
	}
	return true;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioStart(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Start"),
	TEXT("Spawns SceneGraph sound entities on a ring around the player to hear the Mass active sound path against the UAudioComponent paths."
		"\nRadPerSec orbits the sounds every frame so a spatialized asset pans. The default asset is a short ping; use a looping asset to hear Stop and Disable."
		"\nSet SceneGraph.Mass.Audio.Enabled before Start and run in PIE or -game."
		"\nUsage: SceneGraph.Mass.Test.ActiveSound.Start [SoundAssetPath=/Engine/EngineSounds/1kSineTonePing.1kSineTonePing] [Count=1] [RadiusCm=300] [RadPerSec=0] [AutoPlay=1]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&StartHarness));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioStop(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Stop"),
	TEXT("Despawns the SceneGraph audio harness entities."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			StopHarness(OutputDevice);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioPlay(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Play"),
	TEXT("Calls Play on every harness sound: starts it, or restarts one already playing."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (RequireRunning(OutputDevice))
			{
				ForEachSound([](verse::sound_component& Sound) { Sound.Play(); });
				OutputDevice.Log(TEXT("SceneGraph audio harness: Play -> expect the sound to start, or restart from its beginning."));
			}
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioStopSound(
	TEXT("SceneGraph.Mass.Test.ActiveSound.StopSound"),
	TEXT("Calls Stop on every harness sound."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (RequireRunning(OutputDevice))
			{
				ForEachSound([](verse::sound_component& Sound) { Sound.Stop(); });
				OutputDevice.Log(TEXT("SceneGraph audio harness: Stop -> expect silence."));
			}
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioEnable(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Enable"),
	TEXT("Calls Enable on every harness sound."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (RequireRunning(OutputDevice))
			{
				ForEachSound([](verse::sound_component& Sound) { Sound.Enable(); });
				OutputDevice.Log(TEXT("SceneGraph audio harness: Enable -> with AutoPlay on expect the sound to play;"
					" with AutoPlay off the UAudioComponent paths resume and the Mass path stays silent until Play (divergence under review)."));
			}
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioDisable(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Disable"),
	TEXT("Calls Disable on every harness sound."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (RequireRunning(OutputDevice))
			{
				ForEachSound([](verse::sound_component& Sound) { Sound.Disable(); });
				OutputDevice.Log(TEXT("SceneGraph audio harness: Disable -> expect silence, and Play to be ignored until Enable."));
			}
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioSetSound(
	TEXT("SceneGraph.Mass.Test.ActiveSound.SetSound"),
	TEXT("Swaps the asset of every harness sound. A playing sound keeps playing the old asset; the next Play starts the new one."
		"\nUsage: SceneGraph.Mass.Test.ActiveSound.SetSound <SoundAssetPath>"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (!RequireRunning(OutputDevice))
			{
				return;
			}
			if (Args.IsEmpty() || Args[0].IsEmpty())
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: SetSound needs the asset path as its first argument."));
				return;
			}
			ForEachSound([&Args](verse::sound_component& Sound)
				{
					verse::metasound* SoundAsset = NewObject<verse::metasound>(&Sound, NAME_None, RF_Transient);
					SoundAsset->SetAssetPath(Args[0]);
					Sound.DebugSetSoundAsset(SoundAsset);
				});
			OutputDevice.Logf(TEXT("SceneGraph audio harness: SetSound '%s' -> expect no change until the next Play, which plays the new asset."), *Args[0]);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioSetParameter(
	TEXT("SceneGraph.Mass.Test.ActiveSound.SetParameter"),
	TEXT("Sets a MetaSound float input on every harness sound; the asset has to declare it."
		"\nUsage: SceneGraph.Mass.Test.ActiveSound.SetParameter <Name> <FloatValue>"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (!RequireRunning(OutputDevice))
			{
				return;
			}
			if (Args.Num() < 2)
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: SetParameter needs a name and a float value."));
				return;
			}
			const FName ParameterName(*Args[0]);
			const float Value = FCString::Atof(*Args[1]);
			ForEachSound([ParameterName, Value](verse::sound_component& Sound) { Sound.DebugSetFloatParameter(ParameterName, Value); });
			OutputDevice.Logf(TEXT("SceneGraph audio harness: SetParameter %s=%g -> expect the input to take effect on the live sound, and on the next Play after a Stop."), *Args[0], Value);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioTrigger(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Trigger"),
	TEXT("Fires a MetaSound trigger once on every harness sound; the asset has to declare it."
		"\nUsage: SceneGraph.Mass.Test.ActiveSound.Trigger <Name>"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (!RequireRunning(OutputDevice))
			{
				return;
			}
			if (Args.IsEmpty() || Args[0].IsEmpty())
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: Trigger needs the trigger name as its first argument."));
				return;
			}
			const FName TriggerName(*Args[0]);
			ForEachSound([TriggerName](verse::sound_component& Sound) { Sound.DebugExecuteTrigger(TriggerName); });
			OutputDevice.Logf(TEXT("SceneGraph audio harness: Trigger %s -> expect the trigger to fire exactly once on a playing sound, and to be dropped on a stopped one."), *Args[0]);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioRemoveComponent(
	TEXT("SceneGraph.Mass.Test.ActiveSound.RemoveComponent"),
	TEXT("Removes the sound_component of every harness entity while the entity stays in the scene."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (!RequireRunning(OutputDevice))
			{
				return;
			}
			int32 RemovedCount = 0;
			for (const FDrivenSound& Driven : GState->Sounds)
			{
				verse::entity* Entity = Driven.Entity.Get();
				verse::sound_component* Sound = Driven.Sound.Get();
				if (Entity != nullptr && Sound != nullptr && Entity->RemoveComponent(Sound))
				{
					++RemovedCount;
				}
			}
			OutputDevice.Logf(TEXT("SceneGraph audio harness: removed %d sound components -> expect silence; Status should report no audio fragments and no component."), RemovedCount);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioScript(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Script"),
	TEXT("Runs a timed Play / Stop / Enable / Disable sequence on the harness sounds, logging what should be heard at each step. Meaningful with a looping asset."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (!RequireRunning(OutputDevice))
			{
				return;
			}
			GState->ScriptStartSeconds = GState->TimeSeconds;
			GState->NextScriptStep = 0;
			OutputDevice.Logf(TEXT("SceneGraph audio harness: script started, %d steps over %.0f s; follow LogSceneGraphActiveSoundExerciser.")
				, static_cast<int32>(UE_ARRAY_COUNT(GScript)), GScript[UE_ARRAY_COUNT(GScript) - 1].AtSeconds);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioChurn(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Churn"),
	TEXT("After Start, spawns and removes Count sound entities per cycle, FramesBetween frames apart, and logs the spawn and remove costs once the cycles are done."
		"\nRun once per presentation (SceneGraph.Mass.Audio.Enabled, SceneGraph.Mass.Audio.Debug.ForceProxyActor) to A/B them; QuitWhenDone=1 exits the process for unattended runs."
		"\nUsage: SceneGraph.Mass.Test.ActiveSound.Churn [Count=100] [Cycles=20] [FramesBetween=2] [QuitWhenDone=0]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (!RequireRunning(OutputDevice))
			{
				return;
			}
			if (GState->Churn.IsValid())
			{
				OutputDevice.Log(ELogVerbosity::Error, TEXT("SceneGraph audio harness: a churn is already running."));
				return;
			}

			static constexpr int32 DefaultChurnCount = 100;
			static constexpr int32 MaxChurnCount = 4096;
			static constexpr int32 DefaultChurnCycles = 20;
			static constexpr int32 MaxChurnCycles = 1000;
			static constexpr int32 DefaultFramesBetween = 2;
			static constexpr int32 MaxFramesBetween = 600;

			GState->Churn = MakeUnique<FChurn>();
			FChurn& Churn = *GState->Churn;
			Churn.Count = FMath::Clamp((Args.Num() > 0) ? FCString::Atoi(*Args[0]) : DefaultChurnCount, 1, MaxChurnCount);
			Churn.CyclesRemaining = FMath::Clamp((Args.Num() > 1) ? FCString::Atoi(*Args[1]) : DefaultChurnCycles, 1, MaxChurnCycles);
			Churn.FramesBetween = FMath::Clamp((Args.Num() > 2) ? FCString::Atoi(*Args[2]) : DefaultFramesBetween, 0, MaxFramesBetween);
			Churn.bQuitWhenDone = (Args.Num() > 3) && Args[3].ToBool();
			// The first spawn waits one frame so the delta booked against it is not the command's own frame.
			Churn.FramesToWait = 1;

			OutputDevice.Logf(TEXT("SceneGraph audio harness: churn started, %d cycles of %d sounds, %d frames between steps; results land in LogSceneGraphActiveSoundExerciser.")
				, Churn.CyclesRemaining, Churn.Count, Churn.FramesBetween);
		}));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdAudioStatus(
	TEXT("SceneGraph.Mass.Test.ActiveSound.Status"),
	TEXT("Logs the presentation and the Mass audio fragments of every harness sound."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& /*Args*/, UWorld* /*World*/, FOutputDevice& OutputDevice)
		{
			if (RequireRunning(OutputDevice))
			{
				LogStatus(OutputDevice);
			}
		}));

} // namespace UE::SceneGraph::ActiveSoundExerciser

#endif // !UE_BUILD_SHIPPING
