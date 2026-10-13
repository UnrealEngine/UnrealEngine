// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetRegistry/AssetData.h"
#include "CQTest.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundSource.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "SSubsonicPlayActionCard.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicActionEventViewCustomization.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "WaveformLaneData.h"


namespace UE::Subsonic::Editor::Test
{
	namespace PlayActionCardModelTestPrivate
	{
		const FName TestEventName = "TestEvent";
		const FName BoundParameterName = "BoundParameter";

		// The length of the wave the time knobs are measured against, as the card passes it.
		constexpr float WaveSeconds = 2.0f;

		// Only the class path, as the registry reports an asset that has not loaded.
		FAssetData MakeAssetData(const UClass& Class)
		{
			FAssetData AssetData;
			AssetData.AssetClassPath = Class.GetClassPathName();
			return AssetData;
		}

		USoundWave* MakeWave()
		{
			return NewObject<USoundWave>(GetTransientPackage());
		}

		// Constructed through reflection: the action's virtuals are not exported, so a stack instance here
		// would not link.
		TInstancedStruct<Core::FSubsonicEventActionBase> MakePlayAction()
		{
			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction;
			PlayAction.InitializeAsScriptStruct(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			return PlayAction;
		}

		// Transactional, as the editor makes every collection it opens; Modify records nothing without it.
		USubsonicEventCollection* MakeCollectionWithPlayAction(Core::FActionHandle& OutActionHandle)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(TestEventName);

			const Core::FEventHandle EventHandle = { .Collection = Collection->GetHandle(), .EventName = TestEventName };
			if (Core::FSubsonicEventActionDefinition* Action = Definition.AddAction(EventHandle))
			{
				Action->SetAction(MakePlayAction());
			}

			OutActionHandle = { .Event = EventHandle, .Index = 0 };
			return Collection;
		}
	} // namespace PlayActionCardModelTestPrivate

	TEST_CLASS_WITH_FLAGS(PlayActionCardModelTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(ResolveSoundKindFollowsExactClass)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsTrue(ResolveSoundKind(nullptr) == ESoundKind::None));
			ASSERT_THAT(IsTrue(ResolveSoundKind(MakeWave()) == ESoundKind::Wave));
			ASSERT_THAT(IsTrue(ResolveSoundKind(NewObject<USoundWaveProcedural>(GetTransientPackage())) == ESoundKind::Other));
			ASSERT_THAT(IsTrue(ResolveSoundKind(NewObject<UMetaSoundSource>(GetTransientPackage())) == ESoundKind::Other));
		}

		TEST_METHOD(CardShowsInSoundModeWithoutASoundOrForAPlainWave)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			ASSERT_THAT(IsTrue(HasCard(*Play)));
			Play->Context.Sounds = { MakeWave() };
			ASSERT_THAT(IsTrue(HasCard(*Play)));
			Play->Context.Sounds = { NewObject<UMetaSoundSource>(GetTransientPackage()) };
			ASSERT_THAT(IsFalse(HasCard(*Play)));
			Play->Context.Sounds = { NewObject<USoundWaveProcedural>(GetTransientPackage()) };
			ASSERT_THAT(IsFalse(HasCard(*Play)));

			// A selector shows no Sound, so a card would offer to set one and replace its waves.
			Play->Context.Sounds = { MakeWave() };
			Play->Context.SetSoundMode(TInstancedStruct<FGeneratorSourceSoundMode>::Make<FGeneratorSourceSoundMode_Random>());
			ASSERT_THAT(IsFalse(HasCard(*Play)));
		}

		TEST_METHOD(IsWaveAssetMatchesOnlyExactSoundWave)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsTrue(IsWaveAsset(MakeAssetData(*USoundWave::StaticClass()))));
			ASSERT_THAT(IsFalse(IsWaveAsset(MakeAssetData(*USoundWaveProcedural::StaticClass()))));
			ASSERT_THAT(IsFalse(IsWaveAsset(MakeAssetData(*UMetaSoundSource::StaticClass()))));
			ASSERT_THAT(IsFalse(IsWaveAsset(FAssetData())));
		}

		TEST_METHOD(CanAcceptWaveNeedsEditableUnboundSound)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			ASSERT_THAT(IsTrue(CanAcceptWave(*Play, false)));
			ASSERT_THAT(IsFalse(CanAcceptWave(*Play, true)));

			// The path the Details binding extension writes for the Sound inside Context.
			ASSERT_THAT(IsTrue(GetSoundPropertyPath() == FName("Context.Sounds[0]")));

			Play->AddPropertyBinding(BoundParameterName, GetSoundPropertyPath());
			ASSERT_THAT(IsTrue(IsSoundBound(*Play)));
			ASSERT_THAT(IsFalse(CanAcceptWave(*Play, false)));
			Play->RemovePropertyBinding(GetSoundPropertyPath());
			ASSERT_THAT(IsFalse(IsSoundBound(*Play)));

			Play->AddPropertyBinding(BoundParameterName, "Parameters.Volume");
			ASSERT_THAT(IsFalse(IsSoundBound(*Play)));
			ASSERT_THAT(IsTrue(CanAcceptWave(*Play, false)));
		}

		TEST_METHOD(SetSoundWritesOneUndoableEdit)
		{
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithPlayAction(ActionHandle);
			FActionEventViewContext Context;
			Context.ActionHandle = ActionHandle;
			Context.Collection = Collection;

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			USoundWave* Wave = MakeWave();
			SSubsonicPlayActionCard::SetSound(Context, Wave);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			// Neither the Sound already held nor one other than a plain wave opens a transaction: a MetaSound is set
			// in the Inspector, where the card gives way to its parameters.
			SSubsonicPlayActionCard::SetSound(Context, Wave);
			SSubsonicPlayActionCard::SetSound(Context, NewObject<UMetaSoundSource>(GetTransientPackage()));
			SSubsonicPlayActionCard::SetSound(Context, NewObject<USoundWaveProcedural>(GetTransientPackage()));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.GetSound() == Wave));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsNull(Play->Context.GetSound()));
		}

		TEST_METHOD(FilterKnobsStoreZeroAtTheirBypassEnd)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			const FKnobSpec LowPass = GetKnobSpec(EKnob::LowPass, WaveSeconds);
			ASSERT_THAT(IsTrue(KnobValueToArcPosition(LowPass, 0.0f) == 1.0f));
			ASSERT_THAT(IsTrue(ArcPositionToKnobValue(LowPass, 1.0f) == 0.0f));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(LowPass.MinValue, ArcPositionToKnobValue(LowPass, 0.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(2000.0f, ArcPositionToKnobValue(LowPass, KnobValueToArcPosition(LowPass, 2000.0f)), 0.5f)));

			const FKnobSpec HighPass = GetKnobSpec(EKnob::HighPass, WaveSeconds);
			ASSERT_THAT(IsTrue(KnobValueToArcPosition(HighPass, 0.0f) == 0.0f));
			ASSERT_THAT(IsTrue(ArcPositionToKnobValue(HighPass, 0.0f) == 0.0f));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(HighPass.MaxValue, ArcPositionToKnobValue(HighPass, 1.0f), 0.5f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(500.0f, ArcPositionToKnobValue(HighPass, KnobValueToArcPosition(HighPass, 500.0f)), 0.1f)));

			// A cutoff below the arc, typed in Details, pins the arc to its end but still reads as its number.
			ASSERT_THAT(IsTrue(KnobValueToArcPosition(HighPass, 10.0f) == 0.0f));
			ASSERT_THAT(IsFalse(IsKnobBypassed(HighPass, 10.0f)));
			ASSERT_THAT(IsTrue(IsKnobBypassed(HighPass, 0.0f)));
			ASSERT_THAT(IsTrue(FormatKnobValue(HighPass, 10.0f).ToString().StartsWith(TEXT("10"))));
		}

		TEST_METHOD(VolumeKnobPutsUnityGainMidArc)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			// Linear in amplitude, as the mock's 0 .. 2 gain knob is.
			const FKnobSpec Volume = GetKnobSpec(EKnob::Volume, WaveSeconds);
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, KnobValueToArcPosition(Volume, 0.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(Volume.MinValue, ArcPositionToKnobValue(Volume, 0.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(Volume.MaxValue, ArcPositionToKnobValue(Volume, 1.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(-6.0f, ArcPositionToKnobValue(Volume, KnobValueToArcPosition(Volume, -6.0f)), 0.01f)));
		}

		TEST_METHOD(PitchKnobPutsNoShiftMidArc)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			const FKnobSpec Pitch = GetKnobSpec(EKnob::Pitch, WaveSeconds);
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, KnobValueToArcPosition(Pitch, 0.0f))));
			ASSERT_THAT(IsTrue(ArcPositionToKnobValue(Pitch, 0.0f) == Pitch.MinValue));
			ASSERT_THAT(IsTrue(ArcPositionToKnobValue(Pitch, 1.0f) == Pitch.MaxValue));
			ASSERT_THAT(IsTrue(FormatKnobValue(Pitch, -12.0f).ToString().StartsWith(TEXT("-12"))));

			// Signed and not a time knob, so neither the floor nor the wave's length clamps it.
			ASSERT_THAT(IsTrue(ClampKnobValue(Pitch, -30.0f) == -30.0f));
			ASSERT_THAT(IsTrue(ClampKnobValue(Pitch, 30.0f) == 30.0f));
		}

		TEST_METHOD(KnobEditedStateFollowsTheStructDefault)
		{
			using namespace PlayActionCardModel;

			FGeneratorSourceBaseParameters Parameters;
			for (const EKnob Knob : { EKnob::Volume, EKnob::Pitch, EKnob::LowPass, EKnob::HighPass, EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
			{
				ASSERT_THAT(IsFalse(IsKnobEdited(Parameters, Knob)));
			}

			WriteKnobValue(Parameters, EKnob::Volume, -6.0f);
			ASSERT_THAT(IsTrue(Parameters.Volume == -6.0f));
			ASSERT_THAT(IsTrue(IsKnobEdited(Parameters, EKnob::Volume)));

			WriteKnobValue(Parameters, EKnob::Volume, GetKnobDefaultValue(EKnob::Volume));
			ASSERT_THAT(IsFalse(IsKnobEdited(Parameters, EKnob::Volume)));

			// Only Volume and Pitch may go below zero, as the fields' ClampMin metadata says.
			WriteKnobValue(Parameters, EKnob::Pitch, -12.0f);
			ASSERT_THAT(IsTrue(Parameters.PitchShift == -12.0f));
			WriteKnobValue(Parameters, EKnob::Attack, -1.0f);
			ASSERT_THAT(IsTrue(Parameters.AttackTime == 0.0f));

			// Each envelope and window knob writes its own field.
			WriteKnobValue(Parameters, EKnob::Decay, 0.75f);
			WriteKnobValue(Parameters, EKnob::Release, 1.5f);
			WriteKnobValue(Parameters, EKnob::Start, 0.25f);
			WriteKnobValue(Parameters, EKnob::Stop, 1.25f);
			ASSERT_THAT(IsTrue(Parameters.DecayTime == 0.75f));
			ASSERT_THAT(IsTrue(Parameters.ReleaseTime == 1.5f));
			ASSERT_THAT(IsTrue(Parameters.StartTime == 0.25f));
			ASSERT_THAT(IsTrue(Parameters.StopTime == 1.25f));
			ASSERT_THAT(IsFalse(IsKnobEdited(Parameters, EKnob::Attack)));
		}

		TEST_METHOD(TimeKnobsStopAtTheWavesLength)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			// Without a plain wave to measure, the time knobs keep a ten second range.
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(nullptr) == 10.0f));
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(NewObject<USoundWaveProcedural>(GetTransientPackage())) == 10.0f));

			USoundWave* Wave = MakeWave();
			Wave->Duration = 2.5f;
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(Wave) == 2.5f));

			for (const EKnob Knob : { EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
			{
				const FKnobSpec Spec = GetKnobSpec(Knob, GetKnobTimeLimit(Wave));
				ASSERT_THAT(IsTrue(Spec.MaxValue == 2.5f));
				ASSERT_THAT(IsTrue(ClampKnobValue(Spec, 5.0f) == 2.5f));
			}

			// The limit is the wave's length, so only the time knobs stop at it.
			ASSERT_THAT(IsTrue(ClampKnobValue(GetKnobSpec(EKnob::LowPass, WaveSeconds), 30000.0f) == 30000.0f));
			ASSERT_THAT(IsTrue(ClampKnobValue(GetKnobSpec(EKnob::Volume, WaveSeconds), -100.0f) == -100.0f));
		}

		TEST_METHOD(StopKnobReadsEndAtTheTopOfItsArc)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			// Stop stores 0 for "play to the end", which sits at the top of its arc.
			const FKnobSpec Stop = GetKnobSpec(EKnob::Stop, WaveSeconds);
			ASSERT_THAT(IsTrue(KnobValueToArcPosition(Stop, 0.0f) == 1.0f));
			ASSERT_THAT(IsTrue(ArcPositionToKnobValue(Stop, 1.0f) == 0.0f));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.005f, ArcPositionToKnobValue(Stop, 0.5f), 0.0001f)));

			// The bottom of the arc stops just after the wave's start, never at the 0 that means "end".
			ASSERT_THAT(IsTrue(ArcPositionToKnobValue(Stop, 0.0f) > 0.0f));
			ASSERT_THAT(IsFalse(IsKnobBypassed(Stop, ArcPositionToKnobValue(Stop, 0.0f))));
			ASSERT_THAT(IsTrue(FormatKnobValue(Stop, 0.0f).EqualTo(Stop.BypassText)));
			ASSERT_THAT(IsTrue(ParseKnobValue(Stop, Stop.BypassText).Get(-1.0f) == 0.0f));

			const FKnobSpec Start = GetKnobSpec(EKnob::Start, WaveSeconds);
			ASSERT_THAT(IsTrue(KnobValueToArcPosition(Start, 0.0f) == 0.0f));
			ASSERT_THAT(IsFalse(IsKnobBypassed(Start, 0.0f)));
		}

		TEST_METHOD(KnobsKeepTheWindowOpen)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			FGeneratorSourceBaseParameters Parameters;
			Parameters.StartTime = 0.5f;
			Parameters.StopTime = 1.5f;
			const FKnobSpec Start = GetKnobSpec(EKnob::Start, WaveSeconds);
			const FKnobSpec Stop = GetKnobSpec(EKnob::Stop, WaveSeconds);

			// Start stays short of Stop, and Stop past Start, by the lane's minimum window.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.5f - WaveformLaneMinWindowSeconds, ClampKnobToWindow(Start, Parameters, 1.8f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f + WaveformLaneMinWindowSeconds, ClampKnobToWindow(Stop, Parameters, 0.2f))));
			ASSERT_THAT(IsTrue(ClampKnobToWindow(Start, Parameters, 1.0f) == 1.0f));

			// Stop's "end" passes through, and while Stop plays to the end, Start stays short of the wave's end.
			ASSERT_THAT(IsTrue(ClampKnobToWindow(Stop, Parameters, 0.0f) == 0.0f));
			Parameters.StopTime = 0.0f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(WaveSeconds - WaveformLaneMinWindowSeconds, ClampKnobToWindow(Start, Parameters, WaveSeconds))));

			// Other knobs pass through.
			ASSERT_THAT(IsTrue(ClampKnobToWindow(GetKnobSpec(EKnob::Volume, WaveSeconds), Parameters, -12.0f) == -12.0f));
		}

		TEST_METHOD(KnobTextParsesNumbersUnitsAndOff)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			const FKnobSpec LowPass = GetKnobSpec(EKnob::LowPass, WaveSeconds);
			ASSERT_THAT(IsTrue(ParseKnobValue(LowPass, FText::FromString(TEXT("800"))).Get(-1.0f) == 800.0f));
			ASSERT_THAT(IsTrue(ParseKnobValue(LowPass, FText::FromString(TEXT(" 800 hz "))).Get(-1.0f) == 800.0f));
			ASSERT_THAT(IsTrue(ParseKnobValue(LowPass, FormatKnobValue(LowPass, 0.0f)).Get(-1.0f) == 0.0f));
			ASSERT_THAT(IsFalse(ParseKnobValue(LowPass, FText::FromString(TEXT("loud"))).IsSet()));

			// Only a filter reads "off".
			const FKnobSpec Release = GetKnobSpec(EKnob::Release, WaveSeconds);
			ASSERT_THAT(IsFalse(ParseKnobValue(Release, FormatKnobValue(LowPass, 0.0f)).IsSet()));
			ASSERT_THAT(IsTrue(ParseKnobValue(Release, FormatKnobValue(Release, 1.5f)).Get(-1.0f) == 1.5f));
		}

		TEST_METHOD(KnobTextRoundTripsInACommaCulture)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			FInternationalization& Internationalization = FInternationalization::Get();
			const FString OriginalCultureName = Internationalization.GetCurrentCulture()->GetName();
			ON_SCOPE_EXIT
			{
				Internationalization.SetCurrentCulture(OriginalCultureName);
			};
			ASSERT_THAT(IsTrue(Internationalization.SetCurrentCulture(TEXT("de"))));

			// The readout writes "1,50 s" here, so typing it back, or a point, must give the same value.
			const FKnobSpec Release = GetKnobSpec(EKnob::Release, WaveSeconds);
			ASSERT_THAT(IsTrue(FormatKnobValue(Release, 1.5f).ToString().Contains(TEXT(","))));
			ASSERT_THAT(IsTrue(ParseKnobValue(Release, FormatKnobValue(Release, 1.5f)).Get(-1.0f) == 1.5f));
			ASSERT_THAT(IsTrue(ParseKnobValue(Release, FText::FromString(TEXT("1,5 s"))).Get(-1.0f) == 1.5f));
			ASSERT_THAT(IsTrue(ParseKnobValue(Release, FText::FromString(TEXT("1.5 s"))).Get(-1.0f) == 1.5f));
			ASSERT_THAT(IsFalse(ParseKnobValue(Release, FText::FromString(TEXT("1,5x"))).IsSet()));

			// Where a comma is not the decimal separator, a number that stops at one is refused, not read up to it.
			ASSERT_THAT(IsTrue(Internationalization.SetCurrentCulture(TEXT("en"))));
			ASSERT_THAT(IsFalse(ParseKnobValue(Release, FText::FromString(TEXT("1,5 s"))).IsSet()));
		}

		TEST_METHOD(KnobBindingFollowsItsField)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			// The path the Details binding extension writes for a nested struct field.
			ASSERT_THAT(IsTrue(GetKnobPropertyPath(EKnob::Volume) == FName("Parameters.Volume")));

			Play->AddPropertyBinding(BoundParameterName, GetKnobPropertyPath(EKnob::Volume));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, EKnob::Volume)));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, EKnob::LowPass)));
			ASSERT_THAT(IsFalse(IsSoundBound(*Play)));
		}

		TEST_METHOD(LaneEnvelopeFollowsTheWindowVolumeAttackAndDecay)
		{
			using namespace PlayActionCardModel;

			FGeneratorSourceBaseParameters Parameters;
			Parameters.Volume = -6.0f;
			Parameters.AttackTime = 0.5f;
			Parameters.DecayTime = 0.75f;
			Parameters.ReleaseTime = 2.0f;

			FWaveformLaneEnvelope Envelope = MakeLaneEnvelope(Parameters);
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.501f, Envelope.LevelLinear, 0.001f)));
			ASSERT_THAT(IsTrue(Envelope.FadeInSeconds == 0.5f));

			// The decay fades the end of the window; the release applies on Stop, so it is never drawn.
			ASSERT_THAT(IsTrue(Envelope.FadeOutSeconds == 0.75f));

			// Without a Stop the window runs to the end of the wave.
			ASSERT_THAT(IsTrue(Envelope.StartSeconds == 0.0f));
			ASSERT_THAT(IsTrue(Envelope.EndSeconds < 0.0f));

			Parameters.StartTime = 0.25f;
			Parameters.StopTime = 1.5f;
			Envelope = MakeLaneEnvelope(Parameters);
			ASSERT_THAT(IsTrue(Envelope.StartSeconds == 0.25f));
			ASSERT_THAT(IsTrue(Envelope.EndSeconds == 1.5f));
		}

		TEST_METHOD(LaneHandlesDriveTheirKnobs)
		{
			using namespace PlayActionCardModel;

			ASSERT_THAT(IsTrue(GetKnobForLaneHandle(EWaveformLaneHandle::FadeIn) == EKnob::Attack));
			ASSERT_THAT(IsTrue(GetKnobForLaneHandle(EWaveformLaneHandle::FadeOut) == EKnob::Decay));
			ASSERT_THAT(IsTrue(GetKnobForLaneHandle(EWaveformLaneHandle::Level) == EKnob::Volume));
			ASSERT_THAT(IsTrue(GetKnobForLaneHandle(EWaveformLaneHandle::WindowStart) == EKnob::Start));
			ASSERT_THAT(IsTrue(GetKnobForLaneHandle(EWaveformLaneHandle::WindowEnd) == EKnob::Stop));

			// The level writes decibels within the Volume knob's range; a window end dragged to the wave's end is Stop's
			// "end"; other values pass through.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, LaneHandleValueToKnobValue(EWaveformLaneHandle::Level, 1.0f), 0.001f)));
			ASSERT_THAT(IsTrue(LaneHandleValueToKnobValue(EWaveformLaneHandle::Level, 0.0f) == -60.0f));
			ASSERT_THAT(IsTrue(LaneHandleValueToKnobValue(EWaveformLaneHandle::Level, 2.0f) == 6.0f));
			ASSERT_THAT(IsTrue(LaneHandleValueToKnobValue(EWaveformLaneHandle::WindowEnd, -1.0f) == 0.0f));
			ASSERT_THAT(IsTrue(LaneHandleValueToKnobValue(EWaveformLaneHandle::WindowEnd, 1.5f) == 1.5f));
			ASSERT_THAT(IsTrue(LaneHandleValueToKnobValue(EWaveformLaneHandle::WindowStart, 0.25f) == 0.25f));
		}

		TEST_METHOD(SetKnobValueWritesOneUndoableEdit)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithPlayAction(ActionHandle);
			FActionEventViewContext Context;
			Context.ActionHandle = ActionHandle;
			Context.Collection = Collection;

			const FKnobSpec Volume = GetKnobSpec(EKnob::Volume, WaveSeconds);
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			SSubsonicPlayActionCard::SetKnobValue(Context, Volume, -6.0f);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			SSubsonicPlayActionCard::SetKnobValue(Context, Volume, -6.0f);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Parameters.Volume == -6.0f));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Parameters.Volume == 0.0f));

			// A binding drives the field on commit, so the knob writes nothing.
			Core::FSubsonicEventActionDefinition* Definition = Collection->GetMutableDefinition().FindMutableAction(ActionHandle);
			ASSERT_THAT(IsNotNull(Definition));
			Definition->GetMutableActionBase()->AddPropertyBinding(BoundParameterName, GetKnobPropertyPath(EKnob::Attack));
			SSubsonicPlayActionCard::SetKnobValue(Context, GetKnobSpec(EKnob::Attack, WaveSeconds), 1.0f);
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
		}
	};
} // namespace UE::Subsonic::Editor::Test
