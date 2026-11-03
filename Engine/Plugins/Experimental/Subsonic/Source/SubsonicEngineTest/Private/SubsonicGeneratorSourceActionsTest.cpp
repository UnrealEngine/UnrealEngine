// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "Internationalization/Text.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundSource.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicEventCollection.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicValidation.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"

namespace UE::Subsonic::Test
{
	namespace GeneratorSourceActionsTestPrivate
	{
		using FActionStruct = TInstancedStruct<Core::FSubsonicEventActionBase>;

#if WITH_EDITOR
		// Keys rather than messages, so the checks survive rewording.
		TArray<FString> ValidateAction(const FActionStruct& Action)
		{
			const Core::FSubsonicEventCollectionDefinition Definition;
			Core::FSubsonicEvent OwningEvent;
			TArray<Core::Validation::FSubsonicDataValidationContext> Findings;
			Action.Get().IsDataValid(Definition, OwningEvent, 0, Findings);

			TArray<FString> Keys;
			for (const Core::Validation::FSubsonicDataValidationContext& Finding : Findings)
			{
				Keys.Add(FTextInspector::GetKey(Finding.Message).Get(FString()));
			}
			return Keys;
		}
#endif // WITH_EDITOR

		FActionStruct MakePlayAction(USoundWave* Sound)
		{
			FActionStruct Action = FActionStruct::Make<FSubsonicEventAction_GeneratorSourcePlay>();
			if (Sound)
			{
				Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds = { Sound };
			}
			return Action;
		}

		USoundWave* MakeWave()
		{
			return NewObject<USoundWave>(GetTransientPackage());
		}

		template <typename ModeType>
		TInstancedStruct<FGeneratorSourceSoundMode> MakeMode()
		{
			return TInstancedStruct<FGeneratorSourceSoundMode>::Make<ModeType>();
		}
	} // namespace GeneratorSourceActionsTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicGeneratorSourceActionsTest, "Audio.Subsonic.Engine.GeneratorSourceActions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(BaseParametersFillOneFloatPerBuiltInParameter)
		{
			FGeneratorSourceBaseParameters Parameters;
			Parameters.Volume = -6.0f;
			Parameters.PitchShift = 7.0f;
			Parameters.LowpassCutoff = 8000.0f;
			Parameters.HighpassCutoff = 120.0f;
			Parameters.StartTime = 0.125f;
			Parameters.StopTime = 2.5f;
			Parameters.AttackTime = 0.25f;
			Parameters.DecayTime = 0.75f;
			Parameters.ReleaseTime = 1.5f;

			// Distinct values, so a field written under another's name fails.
			const TPair<FName, float> Expected[] =
			{
				{ BuiltInParameters::Volume, -6.0f },
				{ BuiltInParameters::PitchShift, 7.0f },
				{ BuiltInParameters::LowpassCutoff, 8000.0f },
				{ BuiltInParameters::HighpassCutoff, 120.0f },
				{ BuiltInParameters::StartTime, 0.125f },
				{ BuiltInParameters::StopTime, 2.5f },
				{ BuiltInParameters::AttackTime, 0.25f },
				{ BuiltInParameters::DecayTime, 0.75f },
				{ BuiltInParameters::ReleaseTime, 1.5f }
			};

			const FGeneratorSourceParameterStore Store = Parameters.MakeParameterStore();
			ASSERT_THAT(AreEqual(static_cast<int32>(UE_ARRAY_COUNT(Expected)), Store.Parameters.GetNumPropertiesInBag()));

			for (const TPair<FName, float>& Entry : Expected)
			{
				const FPropertyBagPropertyDesc* Desc = Store.Parameters.FindPropertyDescByName(Entry.Key);
				ASSERT_THAT(IsNotNull(Desc));
				ASSERT_THAT(IsTrue(Desc->ValueType == EPropertyBagPropertyType::Float));

				const TValueOrError<float, EPropertyBagResult> Value = Store.Parameters.GetValueFloat(Entry.Key);
				ASSERT_THAT(IsTrue(Value.HasValue()));
				ASSERT_THAT(IsNear(Entry.Value, Value.GetValue(), UE_KINDA_SMALL_NUMBER));
			}
		}

		TEST_METHOD(SoundModePicksItsOneEntry)
		{
			// A new context is in Sound mode, which plays its entry whatever its class and asks for no shuffle.
			FGeneratorSourcePlayContext Context;
			ASSERT_THAT(IsTrue(Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>()));

			FGeneratorSourceWaveShuffle ShuffleState;
			bool bAskedForShuffle = false;
			const auto GetShuffleState = [&ShuffleState, &bAskedForShuffle]() -> FGeneratorSourceWaveShuffle&
			{
				bAskedForShuffle = true;
				return ShuffleState;
			};

			ASSERT_THAT(AreEqual(INDEX_NONE, Context.PickSoundIndex(GetShuffleState)));
			Context.Sounds = { NewObject<UMetaSoundSource>(GetTransientPackage()) };
			ASSERT_THAT(AreEqual(0, Context.PickSoundIndex(GetShuffleState)));
			ASSERT_THAT(IsFalse(bAskedForShuffle));

			// Without a mode nothing plays.
			Context.SoundMode.Reset();
			ASSERT_THAT(AreEqual(INDEX_NONE, Context.PickSoundIndex(GetShuffleState)));
		}

		TEST_METHOD(SelectorPicksOnlyPlainWaves)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			FGeneratorSourcePlayContext Context;
			Context.SoundMode = MakeMode<FGeneratorSourceSoundMode_Random>();
			FGeneratorSourceWaveShuffle ShuffleState;
			bool bAskedForShuffle = false;
			const auto GetShuffleState = [&ShuffleState, &bAskedForShuffle]() -> FGeneratorSourceWaveShuffle&
			{
				bAskedForShuffle = true;
				return ShuffleState;
			};
			ASSERT_THAT(AreEqual(INDEX_NONE, Context.PickSoundIndex(GetShuffleState)));

			// An empty entry and a subclass are never picked, so the one plain wave always is, under either rule.
			Context.Sounds = { nullptr, NewObject<USoundWaveProcedural>(GetTransientPackage()), MakeWave() };
			for (const TInstancedStruct<FGeneratorSourceSoundMode>& Rule : { MakeMode<FGeneratorSourceSoundMode_Random>(), MakeMode<FGeneratorSourceSoundMode_Shuffle>() })
			{
				Context.SoundMode = Rule;
				for (int32 Pick = 0; Pick < 16; ++Pick)
				{
					ASSERT_THAT(AreEqual(2, Context.PickSoundIndex(GetShuffleState)));
				}
			}

			// The selector base has no rule of its own, so it picks nothing.
			Context.SoundMode = MakeMode<FGeneratorSourceSoundMode_Selector>();
			ASSERT_THAT(AreEqual(INDEX_NONE, Context.PickSoundIndex(GetShuffleState)));

			// Random reaches every wave: 300 picks miss one of three with odds of about 1 in 10^52. It never asks for the
			// shuffle, so the subscriber keeps none for it.
			Context.SoundMode = MakeMode<FGeneratorSourceSoundMode_Random>();
			Context.Sounds = { MakeWave(), MakeWave(), MakeWave() };
			bAskedForShuffle = false;
			TSet<int32> Picked;
			for (int32 Pick = 0; Pick < 300; ++Pick)
			{
				const int32 Index = Context.PickSoundIndex(GetShuffleState);
				ASSERT_THAT(IsTrue(Context.Sounds.IsValidIndex(Index)));
				Picked.Add(Index);
			}
			ASSERT_THAT(AreEqual(3, Picked.Num()));
			ASSERT_THAT(IsFalse(bAskedForShuffle));
		}

		TEST_METHOD(ShufflePlaysEveryWaveOncePerPassAndNeverTwiceInARow)
		{
			constexpr int32 NumWaves = 5;
			constexpr int32 NumPasses = 50;

			FGeneratorSourceWaveShuffle Shuffle;
			int32 PreviousIndex = INDEX_NONE;
			TSet<FString> PassOrders;
			for (int32 Pass = 0; Pass < NumPasses; ++Pass)
			{
				TSet<int32> Played;
				FString PassOrder;
				for (int32 Play = 0; Play < NumWaves; ++Play)
				{
					const int32 Index = Shuffle.Next(NumWaves);
					ASSERT_THAT(IsTrue(Index >= 0 && Index < NumWaves));
					ASSERT_THAT(IsTrue(Index != PreviousIndex));
					Played.Add(Index);
					PassOrder.AppendInt(Index);
					PreviousIndex = Index;
				}

				ASSERT_THAT(AreEqual(NumWaves, Played.Num()));
				PassOrders.Add(PassOrder);
			}

			// Each pass is shuffled again: 50 passes of five waves all in one order is out of reach.
			ASSERT_THAT(IsTrue(PassOrders.Num() > 1));

			// One wave has nothing to alternate with, none gives nothing, and a new count starts a pass within it.
			FGeneratorSourceWaveShuffle OneWave;
			ASSERT_THAT(AreEqual(0, OneWave.Next(1)));
			ASSERT_THAT(AreEqual(0, OneWave.Next(1)));
			ASSERT_THAT(AreEqual(INDEX_NONE, OneWave.Next(0)));
			const int32 Index = Shuffle.Next(2);
			ASSERT_THAT(IsTrue(Index == 0 || Index == 1));
		}

		TEST_METHOD(ModeChangeKeepsOnlyWhatTheModePlays)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			USoundWave* Wave = MakeWave();
			USoundWave* OtherWave = MakeWave();

			// Sound mode's wave becomes the selector's first, and only the first comes back.
			FGeneratorSourcePlayContext Context;
			Context.Sounds = { Wave };
			Context.SetSoundMode(MakeMode<FGeneratorSourceSoundMode_Random>());
			ASSERT_THAT(AreEqual(1, Context.Sounds.Num()));
			ASSERT_THAT(IsNull(Context.GetSound()));
			Context.Sounds.Add(OtherWave);
			Context.SetSoundMode(TInstancedStruct<FGeneratorSourceSoundMode>::Make<FGeneratorSourceSoundMode_Sound>());
			ASSERT_THAT(AreEqual(1, Context.Sounds.Num()));
			ASSERT_THAT(IsTrue(Context.GetSound() == Wave));

			// A MetaSound does not carry into Selector mode. Its entry is emptied in place, so the waves after it keep the
			// indices their bindings name.
			Context.SetSoundMode(TInstancedStruct<FGeneratorSourceSoundMode>::Make<FGeneratorSourceSoundMode_Sound>());
			Context.Sounds = { Wave, NewObject<UMetaSoundSource>(GetTransientPackage()), OtherWave };
			Context.SetSoundMode(MakeMode<FGeneratorSourceSoundMode_Random>());
			ASSERT_THAT(AreEqual(3, Context.Sounds.Num()));
			ASSERT_THAT(IsTrue(Context.Sounds[0] == Wave));
			ASSERT_THAT(IsNull(Context.Sounds[1].Get()));
			ASSERT_THAT(IsTrue(Context.Sounds[2] == OtherWave));
		}

		TEST_METHOD(TriggerModeDecidesWhetherAWaveLoopsAndHowManyMayPlay)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			USoundWave* Wave = MakeWave();

			// A new action plays a wave once, up to four at a time.
			const FActionStruct Action = MakePlayAction(Wave);
			const FGeneratorSourceTrigger Default = FGeneratorSourceTrigger::Make(*Wave, Action.Get<FSubsonicEventAction_GeneratorSourcePlay>().TriggerMode);
			ASSERT_THAT(IsFalse(Default.bLoop));
			ASSERT_THAT(AreEqual(4, Default.MaxCount));

			TInstancedStruct<FGeneratorSourceTriggerMode> OneShotMode = TInstancedStruct<FGeneratorSourceTriggerMode>::Make<FGeneratorSourceTriggerMode_OneShot>();
			OneShotMode.GetMutable<FGeneratorSourceTriggerMode_OneShot>().MaxCount = 2;
			const FGeneratorSourceTrigger Limited = FGeneratorSourceTrigger::Make(*Wave, OneShotMode);
			ASSERT_THAT(IsTrue(Limited.CanPlay(1)));
			ASSERT_THAT(IsFalse(Limited.CanPlay(2)));

			// A Max Count of zero is no limit.
			TInstancedStruct<FGeneratorSourceTriggerMode> UnlimitedMode = TInstancedStruct<FGeneratorSourceTriggerMode>::Make<FGeneratorSourceTriggerMode_OneShot>();
			UnlimitedMode.GetMutable<FGeneratorSourceTriggerMode_OneShot>().MaxCount = 0;
			const FGeneratorSourceTrigger Unlimited = FGeneratorSourceTrigger::Make(*Wave, UnlimitedMode);
			ASSERT_THAT(IsFalse(Unlimited.bLoop));
			ASSERT_THAT(IsTrue(Unlimited.CanPlay(100)));

			// A loop has no limit, and neither has an empty mode, which plays the wave once.
			const TInstancedStruct<FGeneratorSourceTriggerMode> LoopMode = TInstancedStruct<FGeneratorSourceTriggerMode>::Make<FGeneratorSourceTriggerMode_Loop>();
			const FGeneratorSourceTrigger Loop = FGeneratorSourceTrigger::Make(*Wave, LoopMode);
			ASSERT_THAT(IsTrue(Loop.bLoop));
			ASSERT_THAT(IsTrue(Loop.CanPlay(100)));

			const FGeneratorSourceTrigger Empty = FGeneratorSourceTrigger::Make(*Wave, TInstancedStruct<FGeneratorSourceTriggerMode>());
			ASSERT_THAT(IsFalse(Empty.bLoop));
			ASSERT_THAT(IsTrue(Empty.CanPlay(100)));

			// A MetaSound ignores the mode and has no limit. It loops unless it declares the OneShot interface, as what a
			// source builder builds does.
			const FGeneratorSourceTrigger MetaSound = FGeneratorSourceTrigger::Make(*NewObject<UMetaSoundSource>(GetTransientPackage()), OneShotMode);
			ASSERT_THAT(IsTrue(MetaSound.bLoop));
			ASSERT_THAT(IsTrue(MetaSound.CanPlay(100)));

			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
			FMetaSoundBuilderNodeInputHandle OnFinishedInput;
			TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;
			// Distinct names: a MetaSound built under the builder's own name would collide with the builder in the transient
			// package, which is fatal.
			const UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
				"SubsonicOneShotTestBuilder", OnPlayOutput, OnFinishedInput, AudioOutInputs, Result, EMetaSoundOutputAudioFormat::Mono, true);
			ASSERT_THAT(IsNotNull(Builder));
			const UMetaSoundSource* OneShotMetaSound = Cast<UMetaSoundSource>(Builder->BuildNewMetaSound("SubsonicOneShotTestSource").GetObject());
			ASSERT_THAT(IsNotNull(OneShotMetaSound));
			ASSERT_THAT(IsFalse(FGeneratorSourceTrigger::Make(*OneShotMetaSound, LoopMode).bLoop));
		}

		// Validation, Inspector visibility and load fixups are editor-only hooks.
#if WITH_EDITOR
		TEST_METHOD(PlaySourceWarnsUnlessItsSoundIsAWaveOrAMetaSound)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_NoSound") }, ValidateAction(MakePlayAction(nullptr))));
			ASSERT_THAT(AreEqual(0, ValidateAction(MakePlayAction(MakeWave())).Num()));
			ASSERT_THAT(AreEqual(0, ValidateAction(MakePlayAction(NewObject<UMetaSoundSource>(GetTransientPackage()))).Num()));

			USoundWaveProcedural* ProceduralWave = NewObject<USoundWaveProcedural>(GetTransientPackage());
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_InvalidClass") }, ValidateAction(MakePlayAction(ProceduralWave))));

			// Loop needs a wave the player can seek; a transient wave has no seekable data, so it plays once.
			FActionStruct LoopAction = MakePlayAction(MakeWave());
			LoopAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().TriggerMode = TInstancedStruct<FGeneratorSourceTriggerMode>::Make<FGeneratorSourceTriggerMode_Loop>();
			ASSERT_THAT(IsFalse(LoopAction.Get<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds[0]->IsSeekable()));
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_LoopNotSeekable") }, ValidateAction(LoopAction)));

			// Sound mode plays only the first of several.
			FActionStruct Action = MakePlayAction(MakeWave());
			Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.Add(MakeWave());
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_ExtraSounds") }, ValidateAction(Action)));
		}

		TEST_METHOD(PlaySourceShowsTheBaseParametersUnlessItsSoundIsAMetaSound)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			const FName ParametersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Parameters);
			ASSERT_THAT(IsTrue(MakePlayAction(nullptr).Get().IsPropertyVisible(ParametersName)));
			ASSERT_THAT(IsTrue(MakePlayAction(MakeWave()).Get().IsPropertyVisible(ParametersName)));

			// A MetaSound plays with Context's store instead, and Context stays in view.
			FActionStruct PlayMetaSound = MakePlayAction(NewObject<UMetaSoundSource>(GetTransientPackage()));
			ASSERT_THAT(IsFalse(PlayMetaSound.Get().IsPropertyVisible(ParametersName)));
			ASSERT_THAT(IsTrue(PlayMetaSound.Get().IsPropertyVisible(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context))));

			// Every selector wave plays with the base parameters.
			PlayMetaSound.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.SoundMode = MakeMode<FGeneratorSourceSoundMode_Random>();
			ASSERT_THAT(IsTrue(PlayMetaSound.Get().IsPropertyVisible(ParametersName)));
		}

		TEST_METHOD(PlaySourceShowsItsTriggerModeUnlessItsSoundIsAMetaSound)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			const FName TriggerModeName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, TriggerMode);
			ASSERT_THAT(IsTrue(MakePlayAction(nullptr).Get().IsPropertyVisible(TriggerModeName)));
			ASSERT_THAT(IsTrue(MakePlayAction(MakeWave()).Get().IsPropertyVisible(TriggerModeName)));

			FActionStruct PlayMetaSound = MakePlayAction(NewObject<UMetaSoundSource>(GetTransientPackage()));
			ASSERT_THAT(IsFalse(PlayMetaSound.Get().IsPropertyVisible(TriggerModeName)));

			// Selector mode plays only waves.
			PlayMetaSound.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.SoundMode = MakeMode<FGeneratorSourceSoundMode_Random>();
			ASSERT_THAT(IsTrue(PlayMetaSound.Get().IsPropertyVisible(TriggerModeName)));
		}

		TEST_METHOD(PlaySourceSelectorWarnsWithoutAPlainWave)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			FActionStruct Action = MakePlayAction(nullptr);
			FGeneratorSourcePlayContext& Context = Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context;
			Context.SoundMode = MakeMode<FGeneratorSourceSoundMode_Random>();
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_NoWaves") }, ValidateAction(Action)));

			Context.Sounds = { nullptr, NewObject<UMetaSoundSource>(GetTransientPackage()) };
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_NoWaves") }, ValidateAction(Action)));

			Context.Sounds.Add(MakeWave());
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("GeneratorSourcePlay_SkippedWaves") }, ValidateAction(Action)));

			Context.Sounds = { MakeWave(), MakeWave() };
			ASSERT_THAT(AreEqual(0, ValidateAction(Action).Num()));
		}
#endif // WITH_EDITOR
	};
} // namespace UE::Subsonic::Test
