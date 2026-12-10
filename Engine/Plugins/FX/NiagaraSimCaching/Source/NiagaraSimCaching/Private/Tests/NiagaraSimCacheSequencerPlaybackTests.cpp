// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneObjectBindingID.h"
#include "Niagara/Sequencer/MovieSceneNiagaraCacheSection.h"
#include "Niagara/Sequencer/MovieSceneNiagaraCacheTrack.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraModule.h"
#include "NiagaraSimCache.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraWorldManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace NiagaraSimCacheSequencerPlaybackTestsLocal
{
	const TCHAR* const TemplateSystemPath = TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst");

	/** Tick resolution and display rate are equal, so a playback frame is one evaluated tick of 1 ms. */
	constexpr int32 TicksPerSecond = 1000;

	/** The cache section covers [0, 4 s), many times the recorded cache duration, so Repeat loops and TimeDilate stretches. */
	constexpr int32 SectionEndTick = 4 * TicksPerSecond;

	constexpr float RecordStepSeconds = 1.0f / 30.0f;
	constexpr int32 WarmupFrames = 3;
	constexpr int32 RecordedFrames = 7;

	/** Ages are compared to 0.1 ms; the smallest error a mutation produces in these cases is several ms. */
	constexpr float AgeTolerance = 1.0e-4f;

	double TickToSeconds(int32 Tick)
	{
		return static_cast<double>(Tick) / TicksPerSecond;
	}

	int32 SecondsToTick(double Seconds)
	{
		return FMath::RoundToInt32(Seconds * TicksPerSecond);
	}

	/**
	 * A game world with one Niagara component recorded into a sim cache, and a transient level sequence whose cache track
	 * is bound to that component. The world never ticks after recording, so the age the sequencer sets is not changed by
	 * the component's own simulation.
	 */
	struct FPlaybackFixture
	{
		UWorld* World = nullptr;
		AActor* Actor = nullptr;
		UNiagaraComponent* Component = nullptr;
		TStrongObjectPtr<UNiagaraSystem> System;
		TStrongObjectPtr<UNiagaraSimCache> SimCache;
		TStrongObjectPtr<ULevelSequence> Sequence;
		UMovieSceneNiagaraCacheSection* Section = nullptr;
		ALevelSequenceActor* SequenceActor = nullptr;
		ULevelSequencePlayer* Player = nullptr;
		FGuid ComponentGuid;
		FString Error;

		~FPlaybackFixture()
		{
			if (Player)
			{
				Player->Stop();
			}
			if (Component)
			{
				Component->DeactivateImmediate();
			}
			if (World)
			{
				if (FNiagaraWorldManager* WorldManager = FNiagaraWorldManager::Get(World))
				{
					WorldManager->FlushComputeAndDeferredQueues(true);
				}
				World->DestroyWorld(false);
				GEngine->DestroyWorldContext(World);
			}
		}

		void TickWorld(int32 NumFrames)
		{
			// Component simulations are only created once the Niagara module has begun a frame.
			FModuleManager::Get().LoadModuleChecked<INiagaraModule>(TEXT("Niagara")).OnBeginFrame();
			for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
			{
				World->Tick(LEVELTICK_All, RecordStepSeconds);
				const FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
				if (Controller.IsValid() && !Component->IsComplete())
				{
					Controller->WaitForConcurrentTickAndFinalize();
				}
				World->SendAllEndOfFrameUpdates();
				// There is no view to flush GPU work, so it is pushed through here.
				if (FNiagaraWorldManager* WorldManager = FNiagaraWorldManager::Get(World))
				{
					WorldManager->FlushComputeAndDeferredQueues(true);
				}
				++GFrameCounter;
			}
		}

		bool Fail(const TCHAR* Message)
		{
			Error = Message;
			return false;
		}

		bool Build(ENiagaraSimCacheSectionStretchMode StretchMode, TFunctionRef<void(UMovieSceneNiagaraCacheSection&)> ConfigureSection)
		{
			System.Reset(LoadObject<UNiagaraSystem>(nullptr, TemplateSystemPath));
			if (!System.IsValid())
			{
				return Fail(TEXT("The DirectionalBurst template system did not load."));
			}
#if WITH_EDITORONLY_DATA
			System->WaitForCompilationComplete(true, false);
#endif
			if (!System->IsReadyToRun())
			{
				return Fail(TEXT("The DirectionalBurst template system is not ready to run."));
			}

			World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("NiagaraSimCacheSequencerTestWorld")));
			if (World == nullptr)
			{
				return Fail(TEXT("The test world was not created."));
			}
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);

			Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System.Get(), FVector::ZeroVector, FRotator::ZeroRotator,
				FVector(1.0), /*bAutoDestroy*/ false, /*bAutoActivate*/ false, ENCPoolMethod::None, /*bPreCullCheck*/ false);
			if (Component == nullptr || Component->GetOwner() == nullptr)
			{
				return Fail(TEXT("The Niagara component and its owning actor were not spawned."));
			}
			Actor = Component->GetOwner();
			// The world has no view, so scalability would otherwise be free to cull the component.
			Component->SetAllowScalability(false);
			Component->Activate(true);

			// The instance has to have simulated before a cache can begin.
			TickWorld(WarmupFrames);
			SimCache.Reset(NewObject<UNiagaraSimCache>(GetTransientPackage(), NAME_None, RF_Transient));
			FNiagaraSimCacheCreateParameters CreateParameters;
			CreateParameters.AttributeCaptureMode = ENiagaraSimCacheAttributeCaptureMode::RenderingOnly;
			if (!SimCache->BeginWrite(CreateParameters, Component))
			{
				return Fail(TEXT("BeginWrite failed on the running component."));
			}
			for (int32 FrameIndex = 0; FrameIndex < RecordedFrames; ++FrameIndex)
			{
				TickWorld(1);
				if (!SimCache->WriteFrame(Component))
				{
					return Fail(TEXT("WriteFrame failed."));
				}
			}
			if (!SimCache->EndWrite() || !SimCache->IsCacheValid())
			{
				return Fail(TEXT("EndWrite did not produce a valid cache."));
			}

			Sequence.Reset(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transient));
			Sequence->Initialize();
			UMovieScene* MovieScene = Sequence->GetMovieScene();
			MovieScene->SetTickResolutionDirectly(FFrameRate(TicksPerSecond, 1));
			MovieScene->SetDisplayRate(FFrameRate(TicksPerSecond, 1));
			MovieScene->SetPlaybackRange(TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(SectionEndTick + TicksPerSecond)));

			// The component is possessed as a child of its actor, the way the sequencer binds a component.
			const FGuid ActorGuid = MovieScene->AddPossessable(TEXT("NiagaraActor"), Actor->GetClass());
			ComponentGuid = MovieScene->AddPossessable(TEXT("NiagaraComponent"), Component->GetClass());
			FMovieScenePossessable* ComponentPossessable = MovieScene->FindPossessable(ComponentGuid);
			if (ComponentPossessable == nullptr)
			{
				return Fail(TEXT("The component possessable was not added."));
			}
			ComponentPossessable->SetParent(ActorGuid, MovieScene);
			Sequence->BindPossessableObject(ComponentGuid, *Component, Actor);

			UMovieSceneNiagaraCacheTrack* Track = MovieScene->AddTrack<UMovieSceneNiagaraCacheTrack>(ComponentGuid);
			Section = Track ? Cast<UMovieSceneNiagaraCacheSection>(Track->CreateNewSection()) : nullptr;
			if (Section == nullptr)
			{
				return Fail(TEXT("The cache track or section was not created."));
			}
			Section->SetRange(TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(SectionEndTick)));
			Section->Params.SimCache = SimCache.Get();
			Section->Params.SectionStretchMode = StretchMode;
			// The player compiles the sequence when it is created, so the section is final before that.
			ConfigureSection(*Section);
			Track->AddSection(*Section);

			FMovieSceneSequencePlaybackSettings Settings;
			Player = ULevelSequencePlayer::CreateLevelSequencePlayer(World, Sequence.Get(), Settings, SequenceActor);
			if (Player == nullptr || SequenceActor == nullptr)
			{
				return Fail(TEXT("The level sequence player was not created."));
			}
			SequenceActor->SetBinding(FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(ActorGuid)), { Actor });

			// A sentinel the sequencer never produces, so an evaluation that does not reach the component is visible.
			Component->SetDesiredAge(-100.0f);
			Component->SetAgeUpdateMode(ENiagaraAgeUpdateMode::TickDeltaTime);
			return true;
		}

		float CacheStart() const
		{
			return SimCache->GetStartSeconds();
		}

		float CacheDuration() const
		{
			return SimCache->GetDurationSeconds();
		}

		/** Jumps the player to Tick, which evaluates the sequence synchronously at that time. */
		void EvaluateAt(int32 Tick)
		{
			Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(FFrameTime(FFrameNumber(Tick)), EUpdatePositionMethod::Jump));
		}

		bool IsComponentBound()
		{
			const TArray<UObject*> BoundObjects = Player->GetBoundObjects(FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(ComponentGuid)));
			return BoundObjects.Contains(Component);
		}
	};
}

/**
 * Time mapping of the Niagara sim cache track during sequencer playback. Inside a section the bound component must play
 * the section's sim cache in DesiredAge mode, at age = cache start + mapped time. TimeDilate stretches the cache once
 * over the section, Repeat loops it by the cache duration, and play rate, reverse, first-loop offset and start/end
 * offsets change the mapped time. A wrong mapping shows the wrong cache frame in a final cinematic render with no error.
 * The expected ages below are worked out from those rules, the section length and the recorded cache duration:
 * TimeDilate: start + duration * (time into section / section length). Repeat: start + (time * play rate + first-loop
 * offset) within one loop of (duration - start and end offsets), plus the start offset; in reverse, start + duration minus
 * that loop time.
 * Recording the cache simulates the system, hence NonNullRHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraSimCacheSequencerPlaybackSpec, "Niagara.SimCaching.SequencerPlayback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	TUniquePtr<NiagaraSimCacheSequencerPlaybackTestsLocal::FPlaybackFixture> Fixture;

	/** Builds the fixture and checks its preconditions; false (with a recorded failure) if the case cannot run. */
	bool BuildFixture(ENiagaraSimCacheSectionStretchMode StretchMode, TFunctionRef<void(UMovieSceneNiagaraCacheSection&)> ConfigureSection);

	/** Evaluates at Tick and checks the cache, the age mode and the desired age the sequencer gave the component. */
	void ExpectAgeAt(int32 Tick, double ExpectedAge, const TCHAR* What);
END_DEFINE_SPEC(FNiagaraSimCacheSequencerPlaybackSpec)

bool FNiagaraSimCacheSequencerPlaybackSpec::BuildFixture(ENiagaraSimCacheSectionStretchMode StretchMode, TFunctionRef<void(UMovieSceneNiagaraCacheSection&)> ConfigureSection)
{
	using namespace NiagaraSimCacheSequencerPlaybackTestsLocal;

	Fixture = MakeUnique<FPlaybackFixture>();
	if (!Fixture->Build(StretchMode, ConfigureSection))
	{
		AddError(FString::Printf(TEXT("Fixture: %s"), *Fixture->Error));
		return false;
	}
	if (!TestTrue(TEXT("Fixture: the recorded cache lasts at least 0.1 s, so the cases below fall inside distinct loops"), Fixture->CacheDuration() >= 0.1f))
	{
		return false;
	}
	if (!TestTrue(TEXT("Fixture: the level sequence binds its component possessable to the recorded Niagara component"), Fixture->IsComponentBound()))
	{
		return false;
	}
	return true;
}

void FNiagaraSimCacheSequencerPlaybackSpec::ExpectAgeAt(int32 Tick, double ExpectedAge, const TCHAR* What)
{
	Fixture->EvaluateAt(Tick);
	UNiagaraComponent* Component = Fixture->Component;
	TestTrue(*FString::Printf(TEXT("%s: the component plays the section's sim cache"), What), Component->GetSimCache() == Fixture->SimCache.Get());
	TestTrue(*FString::Printf(TEXT("%s: the component is driven in DesiredAge mode"), What), Component->GetAgeUpdateMode() == ENiagaraAgeUpdateMode::DesiredAge);
	TestEqual(*FString::Printf(TEXT("%s: desired age at tick %d (cache start %.4f s, duration %.4f s)"), What, Tick, Fixture->CacheStart(), Fixture->CacheDuration()),
		Component->GetDesiredAge(), static_cast<float>(ExpectedAge), NiagaraSimCacheSequencerPlaybackTestsLocal::AgeTolerance);
}

void FNiagaraSimCacheSequencerPlaybackSpec::Define()
{
	using namespace NiagaraSimCacheSequencerPlaybackTestsLocal;

	AfterEach([this]()
	{
		Fixture.Reset();
	});

	It("TimeDilate stretches the cache once over the whole section", [this]()
	{
		if (!BuildFixture(ENiagaraSimCacheSectionStretchMode::TimeDilate, [](UMovieSceneNiagaraCacheSection&) {}))
		{
			return;
		}
		const double Start = Fixture->CacheStart();
		const double Duration = Fixture->CacheDuration();
		const double SectionSeconds = TickToSeconds(SectionEndTick);

		ExpectAgeAt(1000, Start + Duration * (1.0 / SectionSeconds), TEXT("TimeDilate a quarter into the section"));
		ExpectAgeAt(3000, Start + Duration * (3.0 / SectionSeconds), TEXT("TimeDilate three quarters into the section"));
	});

	It("Repeat loops the cache by its duration", [this]()
	{
		if (!BuildFixture(ENiagaraSimCacheSectionStretchMode::Repeat, [](UMovieSceneNiagaraCacheSection&) {}))
		{
			return;
		}
		const double Start = Fixture->CacheStart();
		const double Duration = Fixture->CacheDuration();

		// 40% into the third loop.
		const int32 Tick = SecondsToTick(2.4 * Duration);
		ExpectAgeAt(Tick, Start + (TickToSeconds(Tick) - 2.0 * Duration), TEXT("Repeat in the third loop"));
		// 70% into the first loop.
		const int32 FirstLoopTick = SecondsToTick(0.7 * Duration);
		ExpectAgeAt(FirstLoopTick, Start + TickToSeconds(FirstLoopTick), TEXT("Repeat in the first loop"));
	});

	It("Repeat at play rate 2 advances the cache twice as fast", [this]()
	{
		if (!BuildFixture(ENiagaraSimCacheSectionStretchMode::Repeat, [](UMovieSceneNiagaraCacheSection& Section) { Section.Params.PlayRate = 2.0f; }))
		{
			return;
		}
		const double Start = Fixture->CacheStart();
		const double Duration = Fixture->CacheDuration();

		// Cache time 3.4 loops in, i.e. 40% into the fourth loop.
		const int32 Tick = SecondsToTick(3.4 * Duration / 2.0);
		ExpectAgeAt(Tick, Start + (2.0 * TickToSeconds(Tick) - 3.0 * Duration), TEXT("Repeat at play rate 2"));
	});

	It("Repeat in reverse plays each loop backwards", [this]()
	{
		if (!BuildFixture(ENiagaraSimCacheSectionStretchMode::Repeat, [](UMovieSceneNiagaraCacheSection& Section) { Section.Params.bReverse = true; }))
		{
			return;
		}
		const double Start = Fixture->CacheStart();
		const double Duration = Fixture->CacheDuration();

		// 30% into the second loop, which plays from the end backwards.
		const int32 Tick = SecondsToTick(1.3 * Duration);
		ExpectAgeAt(Tick, Start + Duration - (TickToSeconds(Tick) - Duration), TEXT("Repeat reversed"));
	});

	It("Repeat with a first-loop start offset starts the first loop part-way in", [this]()
	{
		int32 OffsetTicks = 0;
		if (!BuildFixture(ENiagaraSimCacheSectionStretchMode::Repeat, [&OffsetTicks](UMovieSceneNiagaraCacheSection& Section)
			{
				OffsetTicks = SecondsToTick(0.3 * Section.Params.SimCache->GetDurationSeconds());
				Section.Params.FirstLoopStartFrameOffset = FFrameNumber(OffsetTicks);
			}))
		{
			return;
		}
		const double Start = Fixture->CacheStart();
		const double Duration = Fixture->CacheDuration();
		const double OffsetSeconds = TickToSeconds(OffsetTicks);

		// Section time 0.2 loops plus the 0.3 offset is half-way through the first loop.
		const int32 FirstLoopTick = SecondsToTick(0.2 * Duration);
		ExpectAgeAt(FirstLoopTick, Start + TickToSeconds(FirstLoopTick) + OffsetSeconds, TEXT("First-loop offset in the first loop"));
		// Section time 1.9 loops plus the 0.3 offset is 20% into the third loop.
		const int32 LaterTick = SecondsToTick(1.9 * Duration);
		ExpectAgeAt(LaterTick, Start + (TickToSeconds(LaterTick) + OffsetSeconds - 2.0 * Duration), TEXT("First-loop offset in a later loop"));
	});

	It("Repeat with start and end offsets loops only the trimmed part of the cache", [this]()
	{
		int32 StartOffsetTicks = 0;
		int32 EndOffsetTicks = 0;
		if (!BuildFixture(ENiagaraSimCacheSectionStretchMode::Repeat, [&StartOffsetTicks, &EndOffsetTicks](UMovieSceneNiagaraCacheSection& Section)
			{
				const double CacheDuration = Section.Params.SimCache->GetDurationSeconds();
				StartOffsetTicks = SecondsToTick(0.2 * CacheDuration);
				EndOffsetTicks = SecondsToTick(0.3 * CacheDuration);
				Section.Params.StartFrameOffset = FFrameNumber(StartOffsetTicks);
				Section.Params.EndFrameOffset = FFrameNumber(EndOffsetTicks);
			}))
		{
			return;
		}
		const double Start = Fixture->CacheStart();
		const double StartOffsetSeconds = TickToSeconds(StartOffsetTicks);
		const double LoopSeconds = Fixture->CacheDuration() - StartOffsetSeconds - TickToSeconds(EndOffsetTicks);

		// 60% into the third trimmed loop.
		const int32 Tick = SecondsToTick(2.6 * LoopSeconds);
		ExpectAgeAt(Tick, Start + StartOffsetSeconds + (TickToSeconds(Tick) - 2.0 * LoopSeconds), TEXT("Start and end offsets"));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
