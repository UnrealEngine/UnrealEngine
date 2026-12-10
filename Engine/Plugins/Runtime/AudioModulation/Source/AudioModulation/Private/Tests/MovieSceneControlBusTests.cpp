// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerPlatformNonRealtime.h"
#include "AudioModulation.h"
#include "AudioModulationLogging.h"
#include "AudioModulationStatics.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "Evaluation/MovieScenePlaybackManager.h"
#include "LevelSequence.h"
#include "LevelSequencePlayer.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "MovieSceneAudioControlBusMixSection.h"
#include "MovieSceneAudioControlBusMixSystem.h"
#include "MovieSceneAudioControlBusMixTrack.h"
#include "MovieSceneAudioControlBusSection.h"
#include "MovieSceneAudioControlBusSystem.h"
#include "MovieSceneAudioControlBusTrack.h"
#include "MovieSceneFwd.h"
#include "PreviewScene.h"
#include "SoundControlBusMix.h"
#include "SoundModulationParameter.h"
#include "UObject/GarbageCollection.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::MovieScene::Tests
{
	constexpr int32 StartTick = 0;
	constexpr int32 TickRes = 60000;
	constexpr int32 DurationTicks = TickRes * 10;
	constexpr int32 DisplayRate = 30;

	// Normalized value the default mix drives its bus to while active. Differs from the parameter's
	// default normalized value (1.0f) so an active mix produces an observable change in the modulator value.
	constexpr float MixStageTargetValue = 0.5f;

	ULevelSequence* CreateTestSequence()
	{
		// Create a test sequence and associated control bus values
		ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage());
		Sequence->Initialize();  // Creates MovieScene subobject
		return Sequence;
	}

	UMovieScene* SetUpDefaultMovieScene(ULevelSequence* Sequence)
	{
		UMovieScene* MovieScene = Sequence->GetMovieScene();

		// Set up movie scene params to make a 10 second sequence matching existing MovieScenePlaybackManagerTests
		MovieScene->SetDisplayRate(FFrameRate(DisplayRate, 1));
		MovieScene->SetTickResolutionDirectly(FFrameRate(TickRes, 1));
		MovieScene->SetPlaybackRange(FFrameNumber(StartTick), DurationTicks);

		MovieScene->Modify();

		return MovieScene;
	}

	UWorld* CreateTestWorldAndSystems(FPreviewScene& PreviewScene)
	{
		UWorld* TestWorld = PreviewScene.GetWorld();

		if (TestWorld == nullptr)
		{
			UE_LOGF(LogAudioModulation, Error, "Test world failed to create");
			return nullptr;
		}
		 
		// Modulators must only be processed from a single thread. A realtime device processes them on its audio render
		// thread, so the test uses its own non-realtime device and renders it from the game thread via RenderTestAudio.
		FAudioDeviceParams Params = FAudioDeviceManager::Get()->GetDefaultParamsForNewWorld();
		Params.Scope = EAudioDeviceScope::Unique;
		Params.AssociatedWorld = TestWorld;
		Params.RenderMode = Audio::EDeviceRenderMode::NonRealtime;
		FAudioDeviceHandle Handle = FAudioDeviceManager::Get()->RequestAudioDevice(Params);
		TestWorld->SetAudioDevice(Handle);

		return TestWorld;
	}

	Audio::FMixerPlatformNonRealtime* GetNonRealtimeAudioRenderer(UWorld* World)
	{
		FAudioDevice* AudioDevice = World ? World->GetAudioDeviceRaw() : nullptr;
		if (AudioDevice == nullptr || !AudioDevice->IsNonRealtime())
		{
			return nullptr;
		}

		// The non-realtime device is always a mixer device on the only non-realtime platform, so the casts are safe given the IsNonRealtime check
		return static_cast<Audio::FMixerPlatformNonRealtime*>(static_cast<Audio::FMixerDevice*>(AudioDevice)->GetAudioMixerPlatform());
	}

	// Renders audio on the calling thread, which processes modulators once per rendered block using the audio clock delta.
	// Rendering a full second spans many blocks, so mix attack and release fades complete before the call returns.
	void RenderTestAudio(Audio::FMixerPlatformNonRealtime& AudioRenderer)
	{
		constexpr double SecondsToRender = 1.0;
		AudioRenderer.RenderAudio(SecondsToRender);
	}

	USoundControlBus* CreateDefaultVolumeControlBus(ULevelSequence* Sequence)
	{
		USoundModulationParameterVolume* Param = NewObject<USoundModulationParameterVolume>(GetTransientPackage(), NAME_None, RF_Transient);
		if (Param == nullptr)
		{
			UE_LOGF(LogAudioModulation, Error, "Modulation parameter failed to create");
			return nullptr;
		}

		USoundControlBus* ControlBus = NewObject<USoundControlBus>(Sequence, NAME_None, RF_Transient);
		if (ControlBus == nullptr)
		{
			UE_LOGF(LogAudioModulation, Error, "Control Bus failed to create");
			return nullptr;
		}

		ControlBus->Parameter = Param;

		return ControlBus;
	}

	USoundControlBus* CreateDefaultPitchControlBus(ULevelSequence* Sequence)
	{
		USoundModulationParameterFrequency* Param = NewObject<USoundModulationParameterFrequency>(GetTransientPackage(), NAME_None, RF_Transient);
		if (Param == nullptr)
		{
			UE_LOGF(LogAudioModulation, Error, "Parameter failed to create");
			return nullptr;
		}

		USoundControlBus* ControlBus = NewObject<USoundControlBus>(Sequence, NAME_None, RF_Transient);
		if (ControlBus == nullptr)
		{
			UE_LOGF(LogAudioModulation, Error, "Control bus failed to create");
			return nullptr;
		}

		ControlBus->Parameter = Param;

		return ControlBus;
	}

	USoundControlBusMix* CreateDefaultControlBusMix(ULevelSequence* Sequence, USoundControlBus* ControlBus)
	{
		USoundControlBusMix* ControlBusMix = NewObject<USoundControlBusMix>(Sequence, NAME_None, RF_Transient);
		if (ControlBusMix == nullptr)
		{
			UE_LOGF(LogAudioModulation, Error, "Control bus mix failed to create");
			return nullptr;
		}

		// Drive the supplied bus to a fixed value while the mix is active
		ControlBusMix->MixStages.Add(FSoundControlBusMixStage(ControlBus, MixStageTargetValue));

		return ControlBusMix;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneControlBusSimpleTest,
		"System.Engine.AudioModulation.ControlBusTrack.SimpleParameterUpdate",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMovieSceneControlBusSimpleTest::RunTest(const FString& Parameters)
	{
		ULevelSequence* Sequence = CreateTestSequence();
		UTEST_NOT_NULL(TEXT("Failed to create level sequence."), Sequence);

		USoundControlBus* ControlBus = CreateDefaultVolumeControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create control bus."), ControlBus);

		UMovieScene* MovieScene = SetUpDefaultMovieScene(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to get MovieScene."), MovieScene);

		ULevelSequencePlayer* Player = NewObject<ULevelSequencePlayer>(GetTransientPackage());
		UTEST_NOT_NULL(TEXT("Failed to create player."), Player);

		// Add new tracks and sections for playing
		UMovieSceneAudioControlBusTrack* BusTrack = Cast<UMovieSceneAudioControlBusTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus track."), BusTrack);

		UMovieSceneAudioControlBusSection* Section = Cast<UMovieSceneAudioControlBusSection>(BusTrack->AddNewControlBus(ControlBus));
		UTEST_NOT_NULL(TEXT("Failed to add control bus section."), Section);

		Section->BusValue.SetDefault(0.0f);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().AllowAudioPlayback(true));
		UWorld* TestWorld = CreateTestWorldAndSystems(PreviewScene);
		// Verify the modulation system is reachable before proceeding
		AudioModulation::FAudioModulationManager* ModSystem = UAudioModulationStatics::GetModulation(TestWorld);
		UTEST_NOT_NULL(TEXT("ModSystem not created"), ModSystem);

		Audio::FMixerPlatformNonRealtime* AudioRenderer = GetNonRealtimeAudioRenderer(TestWorld);
		UTEST_NOT_NULL(TEXT("Non-realtime audio renderer not created"), AudioRenderer);

		// Set up the keyframes in the section to go from max to min volume across the sequence
		TArray<FFrameNumber> FrameTimes = { FFrameNumber(0), FFrameNumber(DurationTicks) };
		TArray<FMovieSceneFloatValue> FrameValues = { FMovieSceneFloatValue(0.0f), FMovieSceneFloatValue(-60.0f) };
		Section->BusValue.Set(FrameTimes, FrameValues);

		// Init world and sequence
		Player->InitializeForTick(TestWorld);
		Player->Initialize(Sequence, TestWorld->PersistentLevel, FLevelSequenceCameraSettings{});

		FMovieSceneRootEvaluationTemplateInstance& EvalTemplate = Player->GetEvaluationTemplate();

		FRootInstanceHandle RootHandle = EvalTemplate.GetRootInstanceHandle();
		TSharedPtr<FMovieSceneEntitySystemRunner> Runner = EvalTemplate.GetRunner();

		// Init the manager to mark the sequence as playing so it evaluates
		FMovieScenePlaybackManager Manager(Sequence);
		Manager.SetPlaybackStatus(EMovieScenePlayerStatus::Playing);

		// Handles updating the sequence to a given frame and processing it
		auto EvaluateAtDisplayFrame = [&](int32 DisplayFrame)
			{
				FMovieScenePlaybackManager::FContexts Contexts;
				Manager.UpdateTo(FFrameTime(FFrameNumber(DisplayFrame)), Contexts);
				for (const FMovieSceneContext& Ctx : Contexts)
				{
					Runner->QueueUpdate(Ctx, RootHandle);
				}
				Runner->Flush();
			};

		// Run tests for start, middle and end of sequence.
		// Evaluate the sequence to those three frame positions
		// Render 1 second of audio so the modulation system processes enough time for the value fading to finish
		// By default the MovieSceneAudioControlBusSystem uses UAudioModulationStatics::UpdateMixByFilter with negative fade time so fade is the smallest value possible
		// Query the modulation value and assert that it matches what we expect using the paramater conversion function
		
		// Evaluate sequence start
		EvaluateAtDisplayFrame(0);
		RenderTestAudio(*AudioRenderer);
		float ActualValue = UAudioModulationStatics::GetModulatorValue(TestWorld, ControlBus);
		UTEST_NEARLY_EQUAL("Starting control bus value", ActualValue, ControlBus->Parameter->ConvertUnitToNormalized(0), UE_SMALL_NUMBER);

		// Evaluate sequence mid point
		EvaluateAtDisplayFrame(DisplayRate * 5);
		RenderTestAudio(*AudioRenderer);
		ActualValue = UAudioModulationStatics::GetModulatorValue(TestWorld, ControlBus);
		UTEST_NEARLY_EQUAL("Middle control bus value", ActualValue, ControlBus->Parameter->ConvertUnitToNormalized(-30), UE_SMALL_NUMBER);

		// Evaluate sequence end
		EvaluateAtDisplayFrame(DisplayRate * 10);
		RenderTestAudio(*AudioRenderer);
		ActualValue = UAudioModulationStatics::GetModulatorValue(TestWorld, ControlBus);
		UTEST_NEARLY_EQUAL("Ending control bus value", ActualValue, ControlBus->Parameter->ConvertUnitToNormalized(-60), UE_SMALL_NUMBER);

		// Clean up assets
		Player->Stop();

		// Tear down template
		EvalTemplate.TearDown();

		// Render to let the deactivated mixes release and clear
		RenderTestAudio(*AudioRenderer);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneControlBusCleanupTest,
		"System.Engine.AudioModulation.ControlBusTrack.SimpleCleanupTest",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMovieSceneControlBusCleanupTest::RunTest(const FString& Parameters)
	{
		ULevelSequence* Sequence = CreateTestSequence();
		UTEST_NOT_NULL(TEXT("Failed to create level sequence."), Sequence);

		USoundControlBus* VolumeControlBus = CreateDefaultVolumeControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create volume control bus."), VolumeControlBus);

		USoundControlBus* FrequencyControlBus = CreateDefaultPitchControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create frequency control bus."), FrequencyControlBus);

		UMovieScene* MovieScene = SetUpDefaultMovieScene(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to get MovieScene."), MovieScene);

		ULevelSequencePlayer* Player = NewObject<ULevelSequencePlayer>(GetTransientPackage());
		UTEST_NOT_NULL(TEXT("Failed to create player."), Player);

		// Add new tracks and sections for playing
		UMovieSceneAudioControlBusTrack* VolumeBusTrack = Cast<UMovieSceneAudioControlBusTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus track."), VolumeBusTrack);

		UMovieSceneAudioControlBusSection* VolumeSection = Cast<UMovieSceneAudioControlBusSection>(VolumeBusTrack->AddNewControlBus(VolumeControlBus));
		UTEST_NOT_NULL(TEXT("Failed to add control bus section."), VolumeSection);

		VolumeSection->BusValue.SetDefault(0.0f);

		UMovieSceneAudioControlBusTrack* PitchBusTrack = Cast<UMovieSceneAudioControlBusTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus track."), PitchBusTrack);

		UMovieSceneAudioControlBusSection* PitchSection = Cast<UMovieSceneAudioControlBusSection>(PitchBusTrack->AddNewControlBus(FrequencyControlBus));
		UTEST_NOT_NULL(TEXT("Failed to add control bus section."), PitchSection);

		PitchSection->BusValue.SetDefault(0.0f);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().AllowAudioPlayback(true));
		UWorld* TestWorld = CreateTestWorldAndSystems(PreviewScene);
		// Verify the modulation system is reachable before proceeding
		AudioModulation::FAudioModulationManager* ModSystem = UAudioModulationStatics::GetModulation(TestWorld);
		UTEST_NOT_NULL(TEXT("ModSystem not created"), ModSystem);

		Audio::FMixerPlatformNonRealtime* AudioRenderer = GetNonRealtimeAudioRenderer(TestWorld);
		UTEST_NOT_NULL(TEXT("Non-realtime audio renderer not created"), AudioRenderer);

		// Set up the keyframes in the section to go from min to max across the sequence
		TArray<FFrameNumber> FrameTimes = { FFrameNumber(0), FFrameNumber(DurationTicks) };
		TArray<FMovieSceneFloatValue> VolumeFrameValues = { FMovieSceneFloatValue(0.0f), FMovieSceneFloatValue(-60.0f) };
		VolumeSection->BusValue.Set(FrameTimes, VolumeFrameValues);

		TArray<FMovieSceneFloatValue> PitchFrameValues = { FMovieSceneFloatValue(20.0f), FMovieSceneFloatValue(20000.0f) };
		PitchSection->BusValue.Set(FrameTimes, PitchFrameValues);

		// Init world and sequence
		Player->InitializeForTick(TestWorld);
		Player->Initialize(Sequence, TestWorld->PersistentLevel, FLevelSequenceCameraSettings{});

		FMovieSceneRootEvaluationTemplateInstance& EvalTemplate = Player->GetEvaluationTemplate();

		FRootInstanceHandle RootHandle = EvalTemplate.GetRootInstanceHandle();
		TSharedPtr<FMovieSceneEntitySystemRunner> Runner = EvalTemplate.GetRunner();

		// Init the manager to mark the sequence as playing so it evaluates
		FMovieScenePlaybackManager Manager(Sequence);
		Manager.SetPlaybackStatus(EMovieScenePlayerStatus::Playing);

		// Handles updating the sequence to a given frame and processing it
		auto EvaluateAtDisplayFrame = [&](int32 DisplayFrame)
			{
				FMovieScenePlaybackManager::FContexts Contexts;
				Manager.UpdateTo(FFrameTime(FFrameNumber(DisplayFrame)), Contexts);
				for (const FMovieSceneContext& Ctx : Contexts)
				{
					Runner->QueueUpdate(Ctx, RootHandle);
				}
				Runner->Flush();
			};

		// Evaluate sequence start
		EvaluateAtDisplayFrame(0);
		RenderTestAudio(*AudioRenderer);
		float ActualValue = UAudioModulationStatics::GetModulatorValue(TestWorld, VolumeControlBus);
		UTEST_NEARLY_EQUAL("Starting control bus value", ActualValue, VolumeControlBus->Parameter->ConvertUnitToNormalized(0), UE_SMALL_NUMBER);

		// After the first evaluation the bus system will have created and activated a USoundControlBusMix proxy.
		// Retrieve it through the entity system linker so we can track its lifecycle.
		UMovieSceneEntitySystemLinker* Linker = Runner->GetLinker();
		UTEST_NOT_NULL(TEXT("Failed to get entity system linker."), Linker);

		UMovieSceneAudioControlBusSystem* BusSystem = Linker->FindSystem<UMovieSceneAudioControlBusSystem>();
		UTEST_NOT_NULL(TEXT("Failed to find audio control bus system."), BusSystem);

		const FAudioControlBusSectionData* VolumeEvaluationData = BusSystem->GetAudioControlBusComponentEvaluationData(VolumeSection);
		UTEST_NOT_NULL(TEXT("No evaluation data found for control bus section."), VolumeEvaluationData);

		USoundControlBusMix* VolumeActiveMix = VolumeEvaluationData->ControlBusMix.Get();
		UTEST_NOT_NULL(TEXT("No control bus mix in evaluation data."), VolumeActiveMix);

		const FAudioControlBusSectionData* PitchEvaluationData = BusSystem->GetAudioControlBusComponentEvaluationData(PitchSection);
		UTEST_NOT_NULL(TEXT("No evaluation data found for control bus section."), PitchEvaluationData);

		USoundControlBusMix* PitchActiveMix = PitchEvaluationData->ControlBusMix.Get();
		UTEST_NOT_NULL(TEXT("No control bus mix in evaluation data."), PitchActiveMix);

		// DeactivateBusMix removes from ActiveBusMixIds synchronously; IsControlBusMixActive checks that set.
		// Verify the mix proxy is registered in FAudioModulationSystem while the sequence is playing.
		UTEST_TRUE("Control bus mix proxy should exist in FAudioModulationSystem during playback", UAudioModulationStatics::IsControlBusMixActive(TestWorld, VolumeActiveMix));
		UTEST_TRUE("Control bus mix proxy should exist in FAudioModulationSystem during playback", UAudioModulationStatics::IsControlBusMixActive(TestWorld, PitchActiveMix));

		// Stopping and tearing down the template calls UMovieSceneAudioControlBusSystem::OnUnlink()
		// which calls ClearBusMixes() -> DeactivateBusMix(), removing the ID from ActiveBusMixIds.
		// Rendering then lets the mix proxies release so they are removed from RefProxies.BusMixes.
		Player->Stop();
		EvalTemplate.TearDown();
		RenderTestAudio(*AudioRenderer);

		// Verify the mix proxy has been removed from FAudioModulationSystem after the sequence ends.
		UTEST_FALSE("Control bus mix proxy should be removed from FAudioModulationSystem after sequence stops",	UAudioModulationStatics::IsControlBusMixActive(TestWorld, VolumeActiveMix));
		UTEST_FALSE("Control bus mix proxy should be removed from FAudioModulationSystem after sequence stops", UAudioModulationStatics::IsControlBusMixActive(TestWorld, PitchActiveMix));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneControlBusMixCleanupTest,
		"System.Engine.AudioModulation.ControlBusTrack.MixCleanupTest",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMovieSceneControlBusMixCleanupTest::RunTest(const FString& Parameters)
	{
		ULevelSequence* Sequence = CreateTestSequence();
		UTEST_NOT_NULL(TEXT("Failed to create level sequence."), Sequence);

		USoundControlBus* VolumeControlBus = CreateDefaultVolumeControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create volume control bus."), VolumeControlBus);

		USoundControlBus* FrequencyControlBus = CreateDefaultPitchControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create frequency control bus."), FrequencyControlBus);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().AllowAudioPlayback(true));
		UWorld* TestWorld = CreateTestWorldAndSystems(PreviewScene);

		// Verify the modulation system is reachable before proceeding
		AudioModulation::FAudioModulationManager* ModSystem = UAudioModulationStatics::GetModulation(TestWorld);
		UTEST_NOT_NULL(TEXT("ModSystem not created"), ModSystem);

		Audio::FMixerPlatformNonRealtime* AudioRenderer = GetNonRealtimeAudioRenderer(TestWorld);
		UTEST_NOT_NULL(TEXT("Non-realtime audio renderer not created"), AudioRenderer);

		// Each mix track drives a single control bus mix
		USoundControlBusMix* VolumeControlBusMix = CreateDefaultControlBusMix(Sequence, VolumeControlBus);
		UTEST_NOT_NULL(TEXT("Failed to create volume control bus mix."), VolumeControlBusMix);

		USoundControlBusMix* PitchControlBusMix = CreateDefaultControlBusMix(Sequence, FrequencyControlBus);
		UTEST_NOT_NULL(TEXT("Failed to create pitch control bus mix."), PitchControlBusMix);

		UMovieScene* MovieScene = SetUpDefaultMovieScene(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to get MovieScene."), MovieScene);

		ULevelSequencePlayer* Player = NewObject<ULevelSequencePlayer>(GetTransientPackage());
		UTEST_NOT_NULL(TEXT("Failed to create player."), Player);

		// Add new mix tracks and sections for playing
		UMovieSceneAudioControlBusMixTrack* VolumeMixTrack = Cast<UMovieSceneAudioControlBusMixTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusMixTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix track."), VolumeMixTrack);

		UMovieSceneAudioControlBusMixSection* VolumeSection = Cast<UMovieSceneAudioControlBusMixSection>(VolumeMixTrack->AddNewControlBusMix(VolumeControlBusMix));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix section."), VolumeSection);

		UMovieSceneAudioControlBusMixTrack* PitchMixTrack = Cast<UMovieSceneAudioControlBusMixTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusMixTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix track."), PitchMixTrack);

		UMovieSceneAudioControlBusMixSection* PitchSection = Cast<UMovieSceneAudioControlBusMixSection>(PitchMixTrack->AddNewControlBusMix(PitchControlBusMix));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix section."), PitchSection);

		// Set up a track section that enables for the whole track and will evaluate as false once the track ends
		const TArray<FFrameNumber> ToggleTimes = { FFrameNumber(StartTick), FFrameNumber(DurationTicks) };
		const TArray<bool> ToggleValues = { true, false };
		VolumeSection->BusValue.AddKeys(ToggleTimes, ToggleValues);
		PitchSection->BusValue.AddKeys(ToggleTimes, ToggleValues);

		// Init world and sequence
		Player->InitializeForTick(TestWorld);
		Player->Initialize(Sequence, TestWorld->PersistentLevel, FLevelSequenceCameraSettings{});

		FMovieSceneRootEvaluationTemplateInstance& EvalTemplate = Player->GetEvaluationTemplate();

		FRootInstanceHandle RootHandle = EvalTemplate.GetRootInstanceHandle();
		TSharedPtr<FMovieSceneEntitySystemRunner> Runner = EvalTemplate.GetRunner();

		// Init the manager to mark the sequence as playing so it evaluates
		FMovieScenePlaybackManager Manager(Sequence);
		Manager.SetPlaybackStatus(EMovieScenePlayerStatus::Playing);

		// Handles updating the sequence to a given frame and processing it
		auto EvaluateAtDisplayFrame = [&](int32 DisplayFrame)
			{
				FMovieScenePlaybackManager::FContexts Contexts;
				Manager.UpdateTo(FFrameTime(FFrameNumber(DisplayFrame)), Contexts);
				for (const FMovieSceneContext& Ctx : Contexts)
				{
					Runner->QueueUpdate(Ctx, RootHandle);
				}
				Runner->Flush();
			};

		// Evaluate sequence start so the mix system activates the bus mixes.
		EvaluateAtDisplayFrame(0);
		RenderTestAudio(*AudioRenderer);

		// After evaluation the mix system will have activated each USoundControlBusMix.
		// Retrieve the tracked mixes through the entity system linker so we can confirm their lifecycle.
		UMovieSceneEntitySystemLinker* Linker = Runner->GetLinker();
		UTEST_NOT_NULL(TEXT("Failed to get entity system linker."), Linker);

		UMovieSceneAudioControlBusMixSystem* MixSystem = Linker->FindSystem<UMovieSceneAudioControlBusMixSystem>();
		UTEST_NOT_NULL(TEXT("Failed to find audio control bus mix system."), MixSystem);

		const UE::MovieScene::AudioControlBusMixSectionData* VolumeSectionData = MixSystem->GetSectionData(FObjectKey(VolumeSection));
		UTEST_NOT_NULL(TEXT("No evaluation data found for control bus volume mix section."), VolumeSectionData);

		USoundControlBusMix* VolumeActiveMix = VolumeSectionData->ControlBusMix.Get();
		UTEST_NOT_NULL(TEXT("No control bus volume mix in evaluation data."), VolumeActiveMix);

		const UE::MovieScene::AudioControlBusMixSectionData* PitchSectionData = MixSystem->GetSectionData(FObjectKey(PitchSection));
		UTEST_NOT_NULL(TEXT("No evaluation data found for control bus pitch mix section."), PitchSectionData);

		USoundControlBusMix* PitchActiveMix = PitchSectionData->ControlBusMix.Get();
		UTEST_NOT_NULL(TEXT("No control bus pitch mix in evaluation data."), PitchActiveMix);

		// ActivateBusMix adds to ActiveBusMixIds synchronously; IsControlBusMixActive checks that set.
		// Verify each mix is registered in FAudioModulationSystem while the toggle is on.
		UTEST_TRUE("Control bus volume mix should be active in FAudioModulationSystem during playback", UAudioModulationStatics::IsControlBusMixActive(TestWorld, VolumeActiveMix));
		UTEST_TRUE("Control bus pitch mix should be active in FAudioModulationSystem during playback", UAudioModulationStatics::IsControlBusMixActive(TestWorld, PitchActiveMix));

		// Evaluate the end of the sequence, where the toggle keys off.
		EvaluateAtDisplayFrame(DisplayRate * 10);
		RenderTestAudio(*AudioRenderer);

		// Tear everything down to clean up the test
		Player->Stop();
		EvalTemplate.TearDown();
		RenderTestAudio(*AudioRenderer);

		// Verify each mix has been removed from FAudioModulationSystem after the toggle turns off.
		UTEST_FALSE("Control bus volume mix should be removed from FAudioModulationSystem after the toggle turns off", UAudioModulationStatics::IsControlBusMixActive(TestWorld, VolumeActiveMix));
		UTEST_FALSE("Control bus pitch mix should be removed from FAudioModulationSystem after the toggle turns off", UAudioModulationStatics::IsControlBusMixActive(TestWorld, PitchActiveMix));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneControlBusMixTest,
		"System.Engine.AudioModulation.ControlBusTrack.MixTrackTest",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMovieSceneControlBusMixTest::RunTest(const FString& Parameters)
	{
		ULevelSequence* Sequence = CreateTestSequence();
		UTEST_NOT_NULL(TEXT("Failed to create level sequence."), Sequence);

		USoundControlBus* ControlBus = CreateDefaultVolumeControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create control bus."), ControlBus);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().AllowAudioPlayback(true));
		UWorld* TestWorld = CreateTestWorldAndSystems(PreviewScene);

		// Verify the modulation system is reachable before proceeding
		AudioModulation::FAudioModulationManager* ModSystem = UAudioModulationStatics::GetModulation(TestWorld);
		UTEST_NOT_NULL(TEXT("ModSystem not created"), ModSystem);

		Audio::FMixerPlatformNonRealtime* AudioRenderer = GetNonRealtimeAudioRenderer(TestWorld);
		UTEST_NOT_NULL(TEXT("Non-realtime audio renderer not created"), AudioRenderer);

		USoundControlBusMix* ControlBusMix = CreateDefaultControlBusMix(Sequence, ControlBus);
		UTEST_NOT_NULL(TEXT("Failed to create control bus mix."), ControlBusMix);

		UMovieScene* MovieScene = SetUpDefaultMovieScene(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to get MovieScene."), MovieScene);

		ULevelSequencePlayer* Player = NewObject<ULevelSequencePlayer>(GetTransientPackage());
		UTEST_NOT_NULL(TEXT("Failed to create player."), Player);

		// Add a mix track and section to toggle the mix during playback
		UMovieSceneAudioControlBusMixTrack* MixTrack = Cast<UMovieSceneAudioControlBusMixTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusMixTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix track."), MixTrack);

		UMovieSceneAudioControlBusMixSection* Section = Cast<UMovieSceneAudioControlBusMixSection>(MixTrack->AddNewControlBusMix(ControlBusMix));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix section."), Section);

		// Set up a short section where the mix will be active and then off by default after that
		const TArray<FFrameNumber> ToggleTimes = { FFrameNumber(0), FFrameNumber((int32)(DurationTicks * 0.5f)) };
		const TArray<bool> ToggleValues = { true, false };
		Section->BusValue.AddKeys(ToggleTimes, ToggleValues);
		Section->BusValue.SetDefault(false);

		// Init world and sequence
		Player->InitializeForTick(TestWorld);
		Player->Initialize(Sequence, TestWorld->PersistentLevel, FLevelSequenceCameraSettings{});

		FMovieSceneRootEvaluationTemplateInstance& EvalTemplate = Player->GetEvaluationTemplate();

		FRootInstanceHandle RootHandle = EvalTemplate.GetRootInstanceHandle();
		TSharedPtr<FMovieSceneEntitySystemRunner> Runner = EvalTemplate.GetRunner();

		// Init the manager to mark the sequence as playing so it evaluates
		FMovieScenePlaybackManager Manager(Sequence);
		Manager.SetPlaybackStatus(EMovieScenePlayerStatus::Playing);

		// Handles updating the sequence to a given frame and processing it
		auto EvaluateAtDisplayFrame = [&](int32 DisplayFrame)
			{
				FMovieScenePlaybackManager::FContexts Contexts;
				Manager.UpdateTo(FFrameTime(FFrameNumber(DisplayFrame)), Contexts);
				for (const FMovieSceneContext& Ctx : Contexts)
				{
					Runner->QueueUpdate(Ctx, RootHandle);
				}
				Runner->Flush();
			};

		// The default normalized value of the bus parameter, queried when no mix is active.
		const float DefaultNormalizedValue = ControlBus->Parameter->ConvertUnitToNormalized(ControlBus->Parameter->GetUnitDefault());

		// Evaluate the start of the sequence so the mix system activates the mix. The mix system is scheduled after
		// the bool channel evaluator (see UMovieSceneAudioControlBusMixSystem's constructor), so a single evaluation
		// reads the up-to-date toggle result and activates the mix.
		EvaluateAtDisplayFrame(0);
		RenderTestAudio(*AudioRenderer);

		// While the mix is active the modulator value should be driven to the mix stage value.
		const float ActivatedValue = UAudioModulationStatics::GetModulatorValue(TestWorld, ControlBus);
		UTEST_NEARLY_EQUAL("Modulator value while mix active", ActivatedValue, MixStageTargetValue, UE_SMALL_NUMBER);

		// The activated value should differ from the default value, proving the mix changed the modulation value.
		UTEST_TRUE("Modulator value should change when the mix is activated", FMath::Abs(ActivatedValue - DefaultNormalizedValue) > UE_KINDA_SMALL_NUMBER);

		// Evaluate past the active section so the toggle reads false and the mix system deactivates the mix.
		EvaluateAtDisplayFrame((int32)(DurationTicks * 0.6f));

		// Deactivation requires two processing passes: in FModulatorBusMixProxy::Update the stage value is sampled
		// and mixed into the bus before the Release fade is reconfigured toward the bus default, so the first pass
		// still mixes in the full stage target. A single render spans many blocks, so both passes run and the 0.1s
		// release fade finishes back at the parameter default.
		RenderTestAudio(*AudioRenderer);

		// With the mix deactivated the modulator value should return to the bus parameter's default.
		const float DeactivatedValue = UAudioModulationStatics::GetModulatorValue(TestWorld, ControlBus);
		UTEST_NEARLY_EQUAL("Modulator value after mix deactivated", DeactivatedValue, DefaultNormalizedValue, UE_SMALL_NUMBER);

		// Tear everything down to clean up the test
		Player->Stop();
		EvalTemplate.TearDown();
		RenderTestAudio(*AudioRenderer);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneControlBusCombinedTracksTest,
		"System.Engine.AudioModulation.ControlBusTrack.CombinedTracksTest",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMovieSceneControlBusCombinedTracksTest::RunTest(const FString& Parameters)
	{
		// This test exercises a control bus track and two control bus mix tracks whose sections all overlap in time.
		// The control bus track drives its bus value across the whole duration, while each mix track toggles its mix
		// on and off at a different point. We verify:
		//   1. The control bus track value changes as expected for the whole duration.
		//   2. Mix A interacts with the same volume parameter as the control bus track, confirm when on we see the volume values multiplied
		//   3. Mix B drives its bus while active and returns to the bus default once its section toggles it off.
		//   4. Each mix is deactivated (cleaned up) at the point its section turns it off, not just at the end.
		//   5. All tracks/mixes are cleaned up when the sequence stops.

		ULevelSequence* Sequence = CreateTestSequence();
		UTEST_NOT_NULL(TEXT("Failed to create level sequence."), Sequence);

		// Create a set of busses to use for interactions
		USoundControlBus* TrackControlBus = CreateDefaultVolumeControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create track control bus."), TrackControlBus);

		USoundControlBus* MixControlBusB = CreateDefaultPitchControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create mix control bus B."), MixControlBusB);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().AllowAudioPlayback(true));
		UWorld* TestWorld = CreateTestWorldAndSystems(PreviewScene);

		// Verify the modulation system is reachable before proceeding
		AudioModulation::FAudioModulationManager* ModSystem = UAudioModulationStatics::GetModulation(TestWorld);
		UTEST_NOT_NULL(TEXT("ModSystem not created"), ModSystem);

		Audio::FMixerPlatformNonRealtime* AudioRenderer = GetNonRealtimeAudioRenderer(TestWorld);
		UTEST_NOT_NULL(TEXT("Non-realtime audio renderer not created"), AudioRenderer);

		// Create two mixes for the overlapping mix tracks, MixA uses the same control bus asset as the control bus track to test interactions
		USoundControlBusMix* ControlBusMixA = CreateDefaultControlBusMix(Sequence, TrackControlBus);
		UTEST_NOT_NULL(TEXT("Failed to create control bus mix A."), ControlBusMixA);

		USoundControlBusMix* ControlBusMixB = CreateDefaultControlBusMix(Sequence, MixControlBusB);
		UTEST_NOT_NULL(TEXT("Failed to create control bus mix B."), ControlBusMixB);

		UMovieScene* MovieScene = SetUpDefaultMovieScene(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to get MovieScene."), MovieScene);

		ULevelSequencePlayer* Player = NewObject<ULevelSequencePlayer>(GetTransientPackage());
		UTEST_NOT_NULL(TEXT("Failed to create player."), Player);

		// Create a control bus track that modifies volume across the whole track
		UMovieSceneAudioControlBusTrack* BusTrack = Cast<UMovieSceneAudioControlBusTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus track."), BusTrack);

		UMovieSceneAudioControlBusSection* TrackSection = Cast<UMovieSceneAudioControlBusSection>(BusTrack->AddNewControlBus(TrackControlBus));
		UTEST_NOT_NULL(TEXT("Failed to add control bus section."), TrackSection);

		TrackSection->BusValue.SetDefault(0.0f);

		// Mix track A: mix turns ON at 10% and OFF at 40% of the duration.
		UMovieSceneAudioControlBusMixTrack* MixTrackA = Cast<UMovieSceneAudioControlBusMixTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusMixTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix track A."), MixTrackA);

		UMovieSceneAudioControlBusMixSection* MixSectionA = Cast<UMovieSceneAudioControlBusMixSection>(MixTrackA->AddNewControlBusMix(ControlBusMixA));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix section A."), MixSectionA);

		// Mix track B: mix stays OFF until 30% of the duration, turns ON, then OFF again at 70%.
		UMovieSceneAudioControlBusMixTrack* MixTrackB = Cast<UMovieSceneAudioControlBusMixTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusMixTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix track B."), MixTrackB);

		UMovieSceneAudioControlBusMixSection* MixSectionB = Cast<UMovieSceneAudioControlBusMixSection>(MixTrackB->AddNewControlBusMix(ControlBusMixB));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix section B."), MixSectionB);

		// Set up the keyframes for the entire duration of the control bus track
		const TArray<FFrameNumber> TrackFrameTimes = { FFrameNumber(StartTick), FFrameNumber(DurationTicks) };
		FMovieSceneFloatValue TrackStartValue(0.0f);
		TrackStartValue.InterpMode = RCIM_Linear;
		FMovieSceneFloatValue TrackEndValue(-60.0f);
		TrackEndValue.InterpMode = RCIM_Linear;
		const TArray<FMovieSceneFloatValue> TrackFrameValues = { TrackStartValue, TrackEndValue };
		TrackSection->BusValue.Set(TrackFrameTimes, TrackFrameValues);

		// Set up tick positions for the mix track toggles
		const int32 MixAOnTick = (int32)(DurationTicks * 0.1f); // Mix A turns on here
		const int32 MixAOffTick = (int32)(DurationTicks * 0.4f); // Mix A turns off here
		const int32 MixBOnTick = (int32)(DurationTicks * 0.3f);  // Mix B turns on here
		const int32 MixBOffTick = (int32)(DurationTicks * 0.7f); // Mix B turns off here

		// Mix A: OFF [0, 10%), ON [10%, 40%), OFF afterwards.
		const TArray<FFrameNumber> MixAToggleTimes = { FFrameNumber(StartTick), FFrameNumber(MixAOnTick), FFrameNumber(MixAOffTick) };
		const TArray<bool> MixAToggleValues = { false, true, false };
		MixSectionA->BusValue.AddKeys(MixAToggleTimes, MixAToggleValues);
		MixSectionA->BusValue.SetDefault(false);

		// Mix B: OFF [0, 30%), ON [30%, 70%), OFF afterwards.
		const TArray<FFrameNumber> MixBToggleTimes = { FFrameNumber(StartTick), FFrameNumber(MixBOnTick), FFrameNumber(MixBOffTick) };
		const TArray<bool> MixBToggleValues = { false, true, false };
		MixSectionB->BusValue.AddKeys(MixBToggleTimes, MixBToggleValues);
		MixSectionB->BusValue.SetDefault(false);

		// Init world and sequence
		Player->InitializeForTick(TestWorld);
		Player->Initialize(Sequence, TestWorld->PersistentLevel, FLevelSequenceCameraSettings{});

		FMovieSceneRootEvaluationTemplateInstance& EvalTemplate = Player->GetEvaluationTemplate();

		FRootInstanceHandle RootHandle = EvalTemplate.GetRootInstanceHandle();
		TSharedPtr<FMovieSceneEntitySystemRunner> Runner = EvalTemplate.GetRunner();

		// Init the manager to mark the sequence as playing so it evaluates
		FMovieScenePlaybackManager Manager(Sequence);
		Manager.SetPlaybackStatus(EMovieScenePlayerStatus::Playing);

		// Handles updating the sequence to a given frame and processing it
		auto EvaluateAtDisplayFrame = [&](int32 DisplayFrame)
			{
				FMovieScenePlaybackManager::FContexts Contexts;
				Manager.UpdateTo(FFrameTime(FFrameNumber(DisplayFrame)), Contexts);
				for (const FMovieSceneContext& Ctx : Contexts)
				{
					Runner->QueueUpdate(Ctx, RootHandle);
				}
				Runner->Flush();
			};

		// Cache the default values for comparison later
		const float MixBusADefault = TrackControlBus->Parameter->ConvertUnitToNormalized(TrackControlBus->Parameter->GetUnitDefault()); // Set our default to match the control bus track
		const float MixBusBDefault = MixControlBusB->Parameter->ConvertUnitToNormalized(MixControlBusB->Parameter->GetUnitDefault());

		// Evaluate the start of the sequence
		EvaluateAtDisplayFrame(0);
		RenderTestAudio(*AudioRenderer);

		// Retrieve the systems for evaluation
		UMovieSceneEntitySystemLinker* Linker = Runner->GetLinker();
		UTEST_NOT_NULL(TEXT("Failed to get entity system linker."), Linker);

		UMovieSceneAudioControlBusSystem* BusSystem = Linker->FindSystem<UMovieSceneAudioControlBusSystem>();
		UTEST_NOT_NULL(TEXT("Failed to find audio control bus system."), BusSystem);

		UMovieSceneAudioControlBusMixSystem* MixSystem = Linker->FindSystem<UMovieSceneAudioControlBusMixSystem>();
		UTEST_NOT_NULL(TEXT("Failed to find audio control bus mix system."), MixSystem);

		// Get the generated mix for the control bus track
		const FAudioControlBusSectionData* TrackEvaluationData = BusSystem->GetAudioControlBusComponentEvaluationData(TrackSection);
		UTEST_NOT_NULL(TEXT("No evaluation data found for control bus track section."), TrackEvaluationData);

		USoundControlBusMix* TrackActiveMix = TrackEvaluationData->ControlBusMix.Get();
		UTEST_NOT_NULL(TEXT("No control bus mix in track evaluation data."), TrackActiveMix);

		// Get the active mix for the mix tracks
		const UE::MovieScene::AudioControlBusMixSectionData* MixSectionDataA = MixSystem->GetSectionData(FObjectKey(MixSectionA));
		UTEST_NOT_NULL(TEXT("No evaluation data found for mix section A."), MixSectionDataA);

		USoundControlBusMix* MixActiveA = MixSectionDataA->ControlBusMix.Get();
		UTEST_NOT_NULL(TEXT("No control bus mix in mix section A evaluation data."), MixActiveA);

		const UE::MovieScene::AudioControlBusMixSectionData* MixSectionDataB = MixSystem->GetSectionData(FObjectKey(MixSectionB));
		UTEST_NOT_NULL(TEXT("No evaluation data found for mix section B."), MixSectionDataB);

		USoundControlBusMix* MixActiveB = MixSectionDataB->ControlBusMix.Get();
		UTEST_NOT_NULL(TEXT("No control bus mix in mix section B evaluation data."), MixActiveB);

		// Get current modulator values

		// The track should start at the default value of 1
		float TrackValue = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Track value at start", TrackValue, 1, UE_SMALL_NUMBER);

		float MixValueA = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Mix A bus value while inactive at start", MixValueA, 1, UE_SMALL_NUMBER);

		float MixValueB = UAudioModulationStatics::GetModulatorValue(TestWorld, MixControlBusB);
		UTEST_NEARLY_EQUAL("Mix B bus value while inactive at start", MixValueB, MixBusBDefault, UE_SMALL_NUMBER);

		// Verify that the mixes are in the correct toggle states on start
		UTEST_FALSE("Mix A should be inactive at start", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveA));
		UTEST_FALSE("Mix B should be inactive at start", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveB));

		// Evaluate 20% into the sequence
		EvaluateAtDisplayFrame((int32)(DisplayRate * 10 * 0.2f));
		RenderTestAudio(*AudioRenderer);

		// Verify the states match what is expected with volume, and the mix toggles match what is expected
		// We expect the bus track and mix track to have the same value which is the mix target value and the current bus track value multiplied
		TrackValue = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Track value at 20%", TrackValue, TrackControlBus->Parameter->ConvertUnitToNormalized(-12) * MixStageTargetValue, UE_SMALL_NUMBER);

		MixValueA = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Mix A bus value while active at 20%", MixValueA, TrackControlBus->Parameter->ConvertUnitToNormalized(-12)* MixStageTargetValue, UE_SMALL_NUMBER);

		MixValueB = UAudioModulationStatics::GetModulatorValue(TestWorld, MixControlBusB);
		UTEST_NEARLY_EQUAL("Mix B bus value while inactive at 20%", MixValueB, MixBusBDefault, UE_SMALL_NUMBER);

		UTEST_TRUE("Mix A should still be active at 20%", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveA));
		UTEST_FALSE("Mix B should still be inactive at 20%", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveB));

		// Evaluate 45% into the sequence
		EvaluateAtDisplayFrame((int32)(DisplayRate * 10 * 0.45f));

		// Deactivating mix A needs two processing passes for the release fade to return the bus to its default; the
		// first pass still mixes in the stage value while configuring the release, the second advances it to default.
		// A single render spans many blocks, so both passes run and Mix B's attack fade completes as well.
		RenderTestAudio(*AudioRenderer);

		TrackValue = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Track value at 45%", TrackValue, TrackControlBus->Parameter->ConvertUnitToNormalized(-27), UE_SMALL_NUMBER);

		// Mix A has been toggled off - its bus should have returned to the parameter default and the mix cleaned up.
		// With the mix disabled no longer applying the 0.5 volume multiplier we now expect to just see the volume value from the control bus track
		MixValueA = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Mix A bus value after its section turns it off", MixValueA, TrackControlBus->Parameter->ConvertUnitToNormalized(-27), UE_SMALL_NUMBER);
		UTEST_FALSE("Mix A should be deactivated after its section turns it off", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveA));

		// Mix B has been toggled on - its bus should now be driven to the stage value and the mix active.
		MixValueB = UAudioModulationStatics::GetModulatorValue(TestWorld, MixControlBusB);
		UTEST_NEARLY_EQUAL("Mix B bus value while active at 45%", MixValueB, MixStageTargetValue, UE_SMALL_NUMBER);
		UTEST_TRUE("Mix B should be active at 45%", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveB));

		// Evaluate 80% into the sequence
		EvaluateAtDisplayFrame((int32)(DisplayRate * 10 * 0.8f));
		RenderTestAudio(*AudioRenderer);

		TrackValue = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Track value at 80%", TrackValue, TrackControlBus->Parameter->ConvertUnitToNormalized(-48), UE_SMALL_NUMBER);

		// We confirm again that the mix track and bus track have the same value as only one is on
		MixValueA = UAudioModulationStatics::GetModulatorValue(TestWorld, TrackControlBus);
		UTEST_NEARLY_EQUAL("Mix A bus value still deactivated at 80%", MixValueA, TrackControlBus->Parameter->ConvertUnitToNormalized(-48), UE_SMALL_NUMBER);
		UTEST_FALSE("Mix A should still be deactivated at 80%", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveA));

		MixValueB = UAudioModulationStatics::GetModulatorValue(TestWorld, MixControlBusB);
		UTEST_NEARLY_EQUAL("Mix B bus value after its section turns it off", MixValueB, MixBusBDefault, UE_SMALL_NUMBER);
		UTEST_FALSE("Mix B should be deactivated after its section turns it off", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveB));

		// The control bus track's mix drives its bus for the entire duration, so it should still be active here.
		UTEST_TRUE("Track control bus mix should still be active during playback", UAudioModulationStatics::IsControlBusMixActive(TestWorld, TrackActiveMix));

		// Teardown and cleanup
		Player->Stop();
		EvalTemplate.TearDown();
		RenderTestAudio(*AudioRenderer);

		UTEST_FALSE("Track control bus mix should be removed after the sequence stops", UAudioModulationStatics::IsControlBusMixActive(TestWorld, TrackActiveMix));
		UTEST_FALSE("Mix A should be removed after the sequence stops", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveA));
		UTEST_FALSE("Mix B should be removed after the sequence stops", UAudioModulationStatics::IsControlBusMixActive(TestWorld, MixActiveB));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneControlBusSectionChannelProxyTest,
		"System.Engine.AudioModulation.ControlBusTrack.SectionChannelProxy",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMovieSceneControlBusSectionChannelProxyTest::RunTest(const FString& Parameters)
	{
		// A section created without a bus (what a script gets from add_section()) used to assert in CacheChannelProxy once its channels were queried.
		ULevelSequence* Sequence = CreateTestSequence();
		UTEST_NOT_NULL(TEXT("Failed to create level sequence."), Sequence);

		UMovieScene* MovieScene = SetUpDefaultMovieScene(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to get MovieScene."), MovieScene);

		UMovieSceneAudioControlBusTrack* BusTrack = Cast<UMovieSceneAudioControlBusTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus track."), BusTrack);

		// Section with no bus
		UMovieSceneAudioControlBusSection* NoBusSection = Cast<UMovieSceneAudioControlBusSection>(BusTrack->CreateNewSection());
		UTEST_NOT_NULL(TEXT("Failed to create control bus section."), NoBusSection);
		BusTrack->AddSection(*NoBusSection);
		UTEST_NULL(TEXT("A newly created section should have no control bus."), NoBusSection->ControlBus.Get());

		const TArrayView<FMovieSceneFloatChannel*> NoBusChannels = NoBusSection->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
		UTEST_EQUAL("A section with no control bus should still expose its value channel", NoBusChannels.Num(), 1);

		// Section with a bus keeps working
		USoundControlBus* ControlBus = CreateDefaultVolumeControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create control bus."), ControlBus);

		UMovieSceneAudioControlBusSection* BusSection = Cast<UMovieSceneAudioControlBusSection>(BusTrack->AddNewControlBus(ControlBus));
		UTEST_NOT_NULL(TEXT("Failed to add control bus section."), BusSection);

		const TArrayView<FMovieSceneFloatChannel*> BusChannels = BusSection->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
		UTEST_EQUAL("A section with a control bus should expose its value channel", BusChannels.Num(), 1);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneControlBusMixDestroyedCleanupTest,
		"System.Engine.AudioModulation.ControlBusTrack.MixDestroyedBeforeCleanupTest",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		bool FMovieSceneControlBusMixDestroyedCleanupTest::RunTest(const FString& Parameters)
	{
		// Regression test for a use-after-free in ClearBusMixes(). EvaluatedBusMixes tracks each mix as a
		// TWeakObjectPtr precisely because the map isn't GC-visible: nothing stops the mix's real owning
		// reference from disappearing before ClearBusMixes runs, e.g. when its owning actor is destroyed out
		// of the normal teardown order. This test forces that race directly, then verifies ClearBusMixes
		// skips the destroyed entry instead of dereferencing freed memory.

		ULevelSequence* Sequence = CreateTestSequence();
		UTEST_NOT_NULL(TEXT("Failed to create level sequence."), Sequence);

		USoundControlBus* ControlBus = CreateDefaultVolumeControlBus(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to create control bus."), ControlBus);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().AllowAudioPlayback(true));
		UWorld* TestWorld = CreateTestWorldAndSystems(PreviewScene);

		// ClearBusMixes only attempts deactivation when GetAudioDeviceFromWorldContext resolves, so a valid
		// modulation system is a real precondition for this test to exercise anything.
		AudioModulation::FAudioModulationManager* ModSystem = UAudioModulationStatics::GetModulation(TestWorld);
		UTEST_NOT_NULL(TEXT("ModSystem not created"), ModSystem);

		USoundControlBusMix* ControlBusMix = CreateDefaultControlBusMix(Sequence, ControlBus);
		UTEST_NOT_NULL(TEXT("Failed to create control bus mix."), ControlBusMix);

		UMovieScene* MovieScene = SetUpDefaultMovieScene(Sequence);
		UTEST_NOT_NULL(TEXT("Failed to get MovieScene."), MovieScene);

		ULevelSequencePlayer* Player = NewObject<ULevelSequencePlayer>(GetTransientPackage());
		UTEST_NOT_NULL(TEXT("Failed to create player."), Player);

		// A single mix track, active for the whole sequence, purely to link the mix system the normal way:
		// an entity system only gets unlinked at teardown if it was actually exercised by an evaluation.
		UMovieSceneAudioControlBusMixTrack* MixTrack = Cast<UMovieSceneAudioControlBusMixTrack>(MovieScene->AddTrack(UMovieSceneAudioControlBusMixTrack::StaticClass()));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix track."), MixTrack);

		UMovieSceneAudioControlBusMixSection* Section = Cast<UMovieSceneAudioControlBusMixSection>(MixTrack->AddNewControlBusMix(ControlBusMix));
		UTEST_NOT_NULL(TEXT("Failed to add control bus mix section."), Section);

		Section->BusValue.SetDefault(true);

		// Init world and sequence
		Player->InitializeForTick(TestWorld);
		Player->Initialize(Sequence, TestWorld->PersistentLevel, FLevelSequenceCameraSettings{});

		FMovieSceneRootEvaluationTemplateInstance& EvalTemplate = Player->GetEvaluationTemplate();

		FRootInstanceHandle RootHandle = EvalTemplate.GetRootInstanceHandle();
		TSharedPtr<FMovieSceneEntitySystemRunner> Runner = EvalTemplate.GetRunner();

		// Init the manager to mark the sequence as playing so it evaluates
		FMovieScenePlaybackManager Manager(Sequence);
		Manager.SetPlaybackStatus(EMovieScenePlayerStatus::Playing);

		// Handles updating the sequence to a given frame and processing it
		auto EvaluateAtDisplayFrame = [&](int32 DisplayFrame)
			{
				FMovieScenePlaybackManager::FContexts Contexts;
				Manager.UpdateTo(FFrameTime(FFrameNumber(DisplayFrame)), Contexts);
				for (const FMovieSceneContext& Ctx : Contexts)
				{
					Runner->QueueUpdate(Ctx, RootHandle);
				}
				Runner->Flush();
			};

		// Evaluate once so the mix system links and records the real section's mix the normal way.
		EvaluateAtDisplayFrame(0);
		ModSystem->ProcessModulators(1);

		UMovieSceneEntitySystemLinker* Linker = Runner->GetLinker();
		UTEST_NOT_NULL(TEXT("Failed to get entity system linker."), Linker);

		UMovieSceneAudioControlBusMixSystem* MixSystem = Linker->FindSystem<UMovieSceneAudioControlBusMixSystem>();
		UTEST_NOT_NULL(TEXT("Failed to find audio control bus mix system."), MixSystem);

		// Inject a second mix the system tracks exactly like the real section's, but owned by nothing else,
		// so we can destroy it deliberately below.
		USoundControlBusMix* DoomedMix = NewObject<USoundControlBusMix>(GetTransientPackage(), NAME_None, RF_Transient);
		UTEST_NOT_NULL(TEXT("Failed to create doomed control bus mix."), DoomedMix);

		const FObjectKey DoomedKey(DoomedMix);
		const UE::MovieScene::AudioControlBusMixSectionData* DoomedData = MixSystem->AddSectionData(DoomedKey, DoomedMix, /*bIsActive=*/false);
		UTEST_NOT_NULL(TEXT("Failed to add doomed section data."), DoomedData);
		UTEST_TRUE("Doomed mix should resolve while still alive", DoomedData->ControlBusMix.IsValid());

		// Keep the sequence and player (and everything they reflect-own: MovieScene, the track, the section,
		// and the real mix) alive across the forced GC pass; only DoomedMix is left unprotected.
		Sequence->AddToRoot();
		Player->AddToRoot();

		// KeepFlags matches the engine's own editor GC passes: DoomedMix is RF_Transient so it's still
		// collected, but RF_NoFlags would also sweep up any unrelated RF_Standalone object elsewhere in
		// the process (e.g. a world orphaned by an unrelated level-streaming bug) without its own Deinitialize.
		DoomedMix = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		// The weak pointer must observe the destruction rather than keep pointing at freed memory.
		UTEST_FALSE("ControlBusMix must report invalid once the doomed mix is destroyed", DoomedData->ControlBusMix.IsValid());

		// Regression check: before the fix, ClearBusMixes (reached from OnUnlink, via TearDown) dereferenced
		// EvaluatedBusMixes' dangling TObjectPtr here and crashed. It must now skip the destroyed entry.
		Player->Stop();
		EvalTemplate.TearDown();
		ModSystem->ProcessModulators(0);

		UTEST_NULL(TEXT("Section data should be cleared after teardown."), MixSystem->GetSectionData(DoomedKey));

		Player->RemoveFromRoot();
		Sequence->RemoveFromRoot();

		return true;
	}
}

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS