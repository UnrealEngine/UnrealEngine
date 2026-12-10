// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioDeviceManager.h"
#include "Components/ActorTestSpawner.h"
#include "HAL/IConsoleManager.h"
#include "CQTest.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "Internationalization/Text.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundSource.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardDataStores/SubsonicGeneratorSourceDataStore.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicExecutor.h"
#include "SubsonicExecutorHost.h"
#include "SubsonicExecutorHostTestAction.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "SubsonicValidation.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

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

		FSoundContainerEntry MakeEntry(USoundWave* Wave)
		{
			FSoundContainerEntry Entry;
			Entry.SoundWave = Wave;
			return Entry;
		}

		FActionStruct MakePlayAction(USoundWave* Sound)
		{
			FActionStruct Action = FActionStruct::Make<FSubsonicEventAction_GeneratorSourcePlay>();
			if (Sound)
			{
				Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.SoundData = { MakeEntry(Sound) };
			}
			return Action;
		}

		USoundWave* MakeWave()
		{
			return NewObject<USoundWave>(GetTransientPackage());
		}

		template <typename ModeType>
		TInstancedStruct<FSoundContainerMode> MakeMode()
		{
			return TInstancedStruct<FSoundContainerMode>::Make<ModeType>();
		}

#if WITH_EDITOR
		// No public API authors event-own parameters, so reach the Parameters member by reflection.
		FSubsonicParameterStore& GetEventParameters(Core::FSubsonicEvent& Event)
		{
			const FStructProperty* ParametersProperty = CastField<FStructProperty>(
				Core::FSubsonicEvent::StaticStruct()->FindPropertyByName(Core::FSubsonicEvent::GetParametersPropertyName()));
			check(ParametersProperty != nullptr);
			return *ParametersProperty->ContainerPtrToValuePtr<FSubsonicParameterStore>(&Event);
		}

		// A collection with an event of each name, each holding one Play Source conformed to Sound mode with its wave.
		USubsonicEventCollection* MakeCollectionWithPlaySources(TConstArrayView<FName> EventNames)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			for (const FName EventName : EventNames)
			{
				Definition.AddEvent(EventName);
				if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction({ .Collection = Collection->GetHandle(), .EventName = EventName }))
				{
					FActionStruct PlayAction = MakePlayAction(MakeWave());
					PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.ConformSoundsToMode();
					ActionDefinition->SetAction(MoveTemp(PlayAction));
				}
			}
			return Collection;
		}

		// Renames OldName to NewName in Store's bag and notifies Collection as the Variables tab's rename does (see
		// ApplyChangesToPropertyDescs in PropertyBagDetails.cpp): the parameter keeps its ID under the new name, the bag
		// migrates to a struct made from the edited descs, and the notification's chain runs from the collection's
		// definition through PathToStore, then into the store's bag. The store and the bag are both named Parameters.
		void RenameAsTheVariablesTabDoes(USubsonicEventCollection& Collection, FSubsonicParameterStore& Store, TConstArrayView<FProperty*> PathToStore, FName OldName, FName NewName)
		{
			FInstancedPropertyBag& Bag = Store.GetParameters();
			TArray<FPropertyBagPropertyDesc> Descs(Bag.GetPropertyBagStruct()->GetPropertyDescs());
			for (FPropertyBagPropertyDesc& Desc : Descs)
			{
				if (Desc.Name == OldName)
				{
					Desc.Name = NewName;
				}
			}
			Bag.MigrateToNewBagStruct(UPropertyBag::GetOrCreateFromDescs(Descs));

			FProperty* DefinitionProperty = USubsonicEventCollection::StaticClass()->FindPropertyByName(USubsonicEventCollection::GetDefinitionPropertyName());
			FProperty* BagProperty = FSubsonicParameterStore::StaticStruct()->FindPropertyByName(FSubsonicParameterStore::GetParametersPropertyName());
			check(DefinitionProperty && BagProperty);
			FEditPropertyChain Chain;
			Chain.AddTail(DefinitionProperty);
			for (FProperty* Property : PathToStore)
			{
				Chain.AddTail(Property);
			}
			Chain.AddTail(BagProperty);
			Chain.SetActivePropertyNode(BagProperty);
			Chain.SetActiveMemberPropertyNode(DefinitionProperty);

			FPropertyChangedEvent ChangedEvent(BagProperty, EPropertyChangeType::ValueSet);
			FPropertyChangedChainEvent ChainEvent(Chain, ChangedEvent);
			UObject& CollectionObject = Collection;
			CollectionObject.PostEditChangeChainProperty(ChainEvent);
		}
#endif // WITH_EDITOR
	} // namespace GeneratorSourceActionsTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicGeneratorSourceActionsTest, "Audio.Subsonic.Engine.GeneratorSourceActions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(ANewContextPlaysOneSoundWithThePlaybackValuesItReads)
		{
			// Sound mode, with the shared playback values in place and the entry type conforming gives each entry.
			const FGeneratorSourcePlayContext Context;
			ASSERT_THAT(IsTrue(Context.IsSoundMode<FSoundContainerMode_Sound>()));
			ASSERT_THAT(IsNotNull(Context.Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>()));
			ASSERT_THAT(IsTrue(FGeneratorSourcePlayContext::GetSoundRules().ContainerDataType == FSoundContainerPlaybackData::StaticStruct()));
			ASSERT_THAT(IsTrue(FGeneratorSourcePlayContext::GetSoundRules().EntryDataType == FSoundContainerEntryPlaybackData::StaticStruct()));

			// Sound mode's one entry is there from the start, empty, so its values and their bindings have a place to live.
			ASSERT_THAT(AreEqual(1, Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(Context.Sounds.SoundData[0].SoundWave.IsNull()));
			ASSERT_THAT(IsNotNull(Context.Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(0)));
		}

		TEST_METHOD(SoundModePicksItsOneEntryWhateverItsClass)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			FGeneratorSourcePlayContext Context;
			FSoundContainerShuffle ShuffleState;
			const auto GetShuffleState = [&ShuffleState]() -> FSoundContainerShuffle&
			{
				return ShuffleState;
			};

			// Its one entry plays nothing until it holds a wave.
			ASSERT_THAT(AreEqual(INDEX_NONE, Context.PickSoundIndex(GetShuffleState)));
			Context.Sounds.SoundData = { MakeEntry(NewObject<UMetaSoundSource>(GetTransientPackage())) };
			ASSERT_THAT(AreEqual(0, Context.PickSoundIndex(GetShuffleState)));
			ASSERT_THAT(IsTrue(Context.GetSound() == Context.Sounds.SoundData[0].SoundWave.Get()));
		}

		TEST_METHOD(ASelectorKeepsOnlyPlainWavesToPick)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			FSoundContainerShuffle ShuffleState;
			const auto GetShuffleState = [&ShuffleState]() -> FSoundContainerShuffle&
			{
				return ShuffleState;
			};

			// Conforming to a selector empties the subclass, so the one plain wave is always the pick, under either rule.
			FGeneratorSourcePlayContext Context;
			Context.Sounds.SoundData = { FSoundContainerEntry(), MakeEntry(NewObject<USoundWaveProcedural>(GetTransientPackage())), MakeEntry(MakeWave()) };
			for (const TInstancedStruct<FSoundContainerMode>& Rule : { MakeMode<FSoundContainerMode_Random>(), MakeMode<FSoundContainerMode_Shuffle>() })
			{
				Context.SetSoundMode(Rule);
				ASSERT_THAT(IsTrue(Context.Sounds.SoundData[1].SoundWave.IsNull()));
				for (int32 Pick = 0; Pick < 16; ++Pick)
				{
					ASSERT_THAT(AreEqual(2, Context.PickSoundIndex(GetShuffleState)));
				}
			}

			// Only Sound mode has a sound for the MetaSound store to read.
			ASSERT_THAT(IsNull(Context.GetSound()));
		}

		TEST_METHOD(ModeChangeKeepsOnlyWhatTheModePlaysAndEachEntrysValues)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			USoundWave* Wave = MakeWave();
			USoundWave* OtherWave = MakeWave();

			// Sound mode's wave becomes the selector's first, with the window it played with, and only the first comes back.
			FGeneratorSourcePlayContext Context;
			Context.Sounds.SoundData = { MakeEntry(Wave) };
			Context.ConformSoundsToMode();
			FSoundContainerEntryPlaybackData* ConformedEntry = Context.Sounds.GetMutableEntryData<FSoundContainerEntryPlaybackData>(0);
			ASSERT_THAT(IsNotNull(ConformedEntry));
			ConformedEntry->StartTime = 0.25f;

			Context.SetSoundMode(MakeMode<FSoundContainerMode_Random>());
			ASSERT_THAT(AreEqual(1, Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsNear(0.25f, Context.Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(0)->StartTime, UE_KINDA_SMALL_NUMBER));

			Context.Sounds.SoundData.Add(MakeEntry(OtherWave));
			Context.SetSoundMode(MakeMode<FSoundContainerMode_Sound>());
			ASSERT_THAT(AreEqual(1, Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(Context.GetSound() == Wave));

			// A selector with no waves comes back to Sound mode with its one entry, empty, and the values it reads.
			Context.SetSoundMode(MakeMode<FSoundContainerMode_Random>());
			Context.Sounds.SoundData.Reset();
			Context.SetSoundMode(MakeMode<FSoundContainerMode_Sound>());
			ASSERT_THAT(AreEqual(1, Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(Context.Sounds.SoundData[0].SoundWave.IsNull()));
			ASSERT_THAT(IsNotNull(Context.Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(0)));

			// A MetaSound does not carry into Selector mode. Its entry is emptied in place, so the waves after it keep the
			// indices their bindings name, and every entry gets the playback values Play Source reads.
			Context.Sounds.SoundData = { MakeEntry(Wave), MakeEntry(NewObject<UMetaSoundSource>(GetTransientPackage())), MakeEntry(OtherWave) };
			Context.SetSoundMode(MakeMode<FSoundContainerMode_Random>());
			ASSERT_THAT(AreEqual(3, Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(Context.Sounds.SoundData[0].SoundWave.Get() == Wave));
			ASSERT_THAT(IsTrue(Context.Sounds.SoundData[1].SoundWave.IsNull()));
			ASSERT_THAT(IsTrue(Context.Sounds.SoundData[2].SoundWave.Get() == OtherWave));
			for (int32 Index = 0; Index < 3; ++Index)
			{
				ASSERT_THAT(IsNotNull(Context.Sounds.GetEntryData<FSoundContainerEntryPlaybackData>(Index)));
			}
		}

		TEST_METHOD(SoundPathsNameTheContainerAndResolveIntoItsPlaybackData)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			ASSERT_THAT(AreEqual(FString(TEXT("Context.Sounds")), FSubsonicEventAction_GeneratorSourcePlay::MakeSoundsPropertyPath().ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Context.Sounds.SoundData[2]")), FSubsonicEventAction_GeneratorSourcePlay::MakeSoundEntryPropertyPath(2).ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Context.Sounds.SoundData[2].SoundWave")), FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(2).ToString()));

			// A binding reaches a wave, an entry's value and a shared value through the instanced playback data.
			FActionStruct Action = MakePlayAction(nullptr);
			FGeneratorSourcePlayContext& Context = Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context;
			Context.Sounds.SoundData = { MakeEntry(MakeWave()), MakeEntry(MakeWave()), MakeEntry(MakeWave()) };
			Context.SetSoundMode(MakeMode<FSoundContainerMode_Shuffle>());

			const UScriptStruct* ActionStruct = Action.GetScriptStruct();
			for (const TCHAR* Path : { TEXT("Context.Sounds.SoundData[2].SoundWave"), TEXT("Context.Sounds.SoundData[2].EntryData.ReleaseTime"), TEXT("Context.Sounds.ContainerData.PitchShift") })
			{
				const Core::BindingUtils::FResolvedActionProperty Resolved = Core::BindingUtils::ResolvePropertyByPath(Action.GetMemory(), ActionStruct, FName(Path));
				ASSERT_THAT(IsNotNull(Resolved.Property));
				ASSERT_THAT(IsNotNull(Resolved.ValueAddress));
			}

			const Core::BindingUtils::FResolvedActionProperty Release = Core::BindingUtils::ResolvePropertyByPath(Action.GetMemory(), ActionStruct, "Context.Sounds.SoundData[2].EntryData.ReleaseTime");
			ASSERT_THAT(IsTrue(Release.ValueAddress == &Context.Sounds.GetMutableEntryData<FSoundContainerEntryPlaybackData>(2)->ReleaseTime));
		}

		TEST_METHOD(TheModesDecideWhetherASoundLoopsWhatTheNextPlayStopsAndHowManyMayPlay)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			USoundWave* Wave = MakeWave();

			// A new action plays a wave once, up to four at a time.
			const FActionStruct Action = MakePlayAction(Wave);
			const FSubsonicEventAction_GeneratorSourcePlay& Play = Action.Get<FSubsonicEventAction_GeneratorSourcePlay>();
			const FGeneratorSourceTrigger Default = FGeneratorSourceTrigger::Make(*Wave, Play.TriggerMode, Play.Context.Sounds.PlaybackMode, Play.MaxCount);
			ASSERT_THAT(IsFalse(Default.bLoop));
			ASSERT_THAT(IsFalse(Default.bStoppedByNextPlay));
			ASSERT_THAT(IsFalse(Default.bSteal));
			ASSERT_THAT(AreEqual(4, Default.MaxCount));

			// Limit lets Max Count sounds play, and a Max Count below one is one.
			const FGeneratorSourceTrigger Limited = FGeneratorSourceTrigger::Make(*Wave, ESubsonicTriggerMode::Limit, ESubsonicPlaybackMode::OneShot, 2);
			ASSERT_THAT(IsTrue(Limited.CanPlay(1)));
			ASSERT_THAT(IsFalse(Limited.CanPlay(2)));
			const FGeneratorSourceTrigger AtLeastOne = FGeneratorSourceTrigger::Make(*Wave, ESubsonicTriggerMode::Limit, ESubsonicPlaybackMode::OneShot, 0);
			ASSERT_THAT(IsTrue(AtLeastOne.CanPlay(0)));
			ASSERT_THAT(IsFalse(AtLeastOne.CanPlay(1)));
			ASSERT_THAT(AreEqual(0, Limited.CountToSteal(2)));

			// Steal lets every play start, stopping the oldest sounds first to leave Max Count - 1 playing. At a Max Count of
			// 1, it plays one sound at a time.
			const FGeneratorSourceTrigger Stealing = FGeneratorSourceTrigger::Make(*Wave, ESubsonicTriggerMode::Steal, ESubsonicPlaybackMode::OneShot, 2);
			ASSERT_THAT(IsFalse(Stealing.bLoop));
			ASSERT_THAT(IsFalse(Stealing.bStoppedByNextPlay));
			ASSERT_THAT(IsTrue(Stealing.bSteal));
			ASSERT_THAT(IsTrue(Stealing.CanPlay(100)));
			ASSERT_THAT(AreEqual(0, Stealing.CountToSteal(1)));
			ASSERT_THAT(AreEqual(1, Stealing.CountToSteal(2)));
			ASSERT_THAT(AreEqual(3, Stealing.CountToSteal(4)));
			ASSERT_THAT(AreEqual(1, FGeneratorSourceTrigger::Make(*Wave, ESubsonicTriggerMode::Steal, ESubsonicPlaybackMode::OneShot, 1).CountToSteal(1)));

			// A loop never ends, so the next play stops it, whatever the trigger mode, with no limit.
			const FGeneratorSourceTrigger Loop = FGeneratorSourceTrigger::Make(*Wave, ESubsonicTriggerMode::Limit, ESubsonicPlaybackMode::Loop, 2);
			ASSERT_THAT(IsTrue(Loop.bLoop));
			ASSERT_THAT(IsTrue(Loop.bStoppedByNextPlay));
			ASSERT_THAT(IsTrue(Loop.CanPlay(100)));
			ASSERT_THAT(AreEqual(0, FGeneratorSourceTrigger::Make(*Wave, ESubsonicTriggerMode::Steal, ESubsonicPlaybackMode::Loop, 2).CountToSteal(100)));

			// A MetaSound that does not declare the OneShot interface plays until stopped, so the next play stops it, with no
			// limit, whatever the modes; the playback mode never loops a MetaSound.
			const FGeneratorSourceTrigger MetaSound = FGeneratorSourceTrigger::Make(*NewObject<UMetaSoundSource>(GetTransientPackage()), ESubsonicTriggerMode::Limit, ESubsonicPlaybackMode::Loop, 2);
			ASSERT_THAT(IsFalse(MetaSound.bLoop));
			ASSERT_THAT(IsTrue(MetaSound.bStoppedByNextPlay));
			ASSERT_THAT(IsTrue(MetaSound.CanPlay(100)));

			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
			FMetaSoundBuilderNodeInputHandle OnFinishedInput;
			TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;
			// Distinct names: a MetaSound built under the builder's own name would collide with the builder in the transient
			// package, which is fatal.
			const UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
				MakeUniqueObjectName(GetTransientPackage(), UMetaSoundSourceBuilder::StaticClass(), "SubsonicOneShotTestBuilder"),
				OnPlayOutput, OnFinishedInput, AudioOutInputs, Result, EMetaSoundOutputAudioFormat::Mono, true);
			ASSERT_THAT(IsNotNull(Builder));
			const UMetaSoundSource* OneShotMetaSound = Cast<UMetaSoundSource>(Builder->BuildNewMetaSound(
				MakeUniqueObjectName(GetTransientPackage(), UMetaSoundSource::StaticClass(), "SubsonicOneShotTestSource")).GetObject());
			ASSERT_THAT(IsNotNull(OneShotMetaSound));

			// One that declares it follows the trigger mode as a wave does, but never loops.
			const FGeneratorSourceTrigger LimitedMetaSound = FGeneratorSourceTrigger::Make(*OneShotMetaSound, ESubsonicTriggerMode::Limit, ESubsonicPlaybackMode::Loop, 2);
			ASSERT_THAT(IsFalse(LimitedMetaSound.bLoop));
			ASSERT_THAT(IsFalse(LimitedMetaSound.bStoppedByNextPlay));
			ASSERT_THAT(IsTrue(LimitedMetaSound.CanPlay(1)));
			ASSERT_THAT(IsFalse(LimitedMetaSound.CanPlay(2)));
			ASSERT_THAT(IsTrue(FGeneratorSourceTrigger::Make(*OneShotMetaSound, ESubsonicTriggerMode::Steal, ESubsonicPlaybackMode::OneShot, 2).bSteal));
		}


		// Validation, Inspector visibility and load fixups are editor-only hooks.
#if WITH_EDITOR
		TEST_METHOD(PlaySourceWarnsUnlessItsSoundIsAWaveOrAMetaSound)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("SoundContainer_NoSound") }, ValidateAction(MakePlayAction(nullptr))));
			ASSERT_THAT(AreEqual(0, ValidateAction(MakePlayAction(MakeWave())).Num()));
			ASSERT_THAT(AreEqual(0, ValidateAction(MakePlayAction(NewObject<UMetaSoundSource>(GetTransientPackage()))).Num()));

			USoundWaveProcedural* ProceduralWave = NewObject<USoundWaveProcedural>(GetTransientPackage());
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("SoundContainer_CannotPlayAlone") }, ValidateAction(MakePlayAction(ProceduralWave))));

			// A binding can supply the sound, which only the play can judge.
			FActionStruct BoundSound = MakePlayAction(nullptr);
			BoundSound.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().AddPropertyBinding("Sound", FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(0));
			ASSERT_THAT(AreEqual(0, ValidateAction(BoundSound).Num()));

			// Loop needs a wave the player can seek, else it plays once. Whether a wave seeks comes from the decoder of the
			// platform's runtime format, which only a context that renders audio has, so a transient wave seeks with an audio
			// device and not under -nosound; the warning follows it either way.
			FActionStruct LoopAction = MakePlayAction(MakeWave());
			LoopAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.PlaybackMode = ESubsonicPlaybackMode::Loop;
			const bool bIsSeekable = LoopAction.Get<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.SoundData[0].SoundWave->IsSeekable();
			const TArray<FString> LoopFindings = bIsSeekable ? TArray<FString>() : TArray<FString>{ TEXT("GeneratorSourcePlay_LoopNotSeekable") };
			ASSERT_THAT(AreEqual(LoopFindings, ValidateAction(LoopAction)));

			// Sound mode plays only the first of several.
			FActionStruct Action = MakePlayAction(MakeWave());
			Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.SoundData.Add(MakeEntry(MakeWave()));
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("SoundContainer_ExtraSounds") }, ValidateAction(Action)));
		}

		TEST_METHOD(PlaySourceShowsTheModesItsSoundFollows)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			const FName TriggerModeName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, TriggerMode);
			const FName MaxCountName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, MaxCount);
			ASSERT_THAT(IsTrue(MakePlayAction(nullptr).Get().IsPropertyVisible(TriggerModeName)));

			// A wave shows both modes, Max Count under either trigger mode, and neither while its container loops, as the next
			// play stops a loop.
			FActionStruct PlayWave = MakePlayAction(MakeWave());
			ASSERT_THAT(IsTrue(PlayWave.Get().IsPropertyVisible(TriggerModeName)));
			ASSERT_THAT(IsTrue(PlayWave.Get().IsPropertyVisible(MaxCountName)));
			PlayWave.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().TriggerMode = ESubsonicTriggerMode::Steal;
			ASSERT_THAT(IsTrue(PlayWave.Get().IsPropertyVisible(TriggerModeName)));
			ASSERT_THAT(IsTrue(PlayWave.Get().IsPropertyVisible(MaxCountName)));
			PlayWave.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().TriggerMode = ESubsonicTriggerMode::Limit;
			PlayWave.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.PlaybackMode = ESubsonicPlaybackMode::Loop;
			ASSERT_THAT(IsFalse(PlayWave.Get().IsPropertyVisible(TriggerModeName)));
			ASSERT_THAT(IsFalse(PlayWave.Get().IsPropertyVisible(MaxCountName)));

			// A binding on the sounds can give a play a sound that plays once, so both modes show whatever its default plays.
			FActionStruct BoundLoopWave = PlayWave;
			BoundLoopWave.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().AddPropertyBinding("Sounds", "Context.Sounds");
			ASSERT_THAT(IsTrue(BoundLoopWave.Get().IsPropertyVisible(TriggerModeName)));
			ASSERT_THAT(IsTrue(BoundLoopWave.Get().IsPropertyVisible(MaxCountName)));

			// A MetaSound that declares the OneShot interface follows the trigger mode, so it shows it, and plays as its graph
			// does, whatever its container's playback mode.
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
			FMetaSoundBuilderNodeInputHandle OnFinishedInput;
			TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;
			const UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
				MakeUniqueObjectName(GetTransientPackage(), UMetaSoundSourceBuilder::StaticClass(), "SubsonicVisibleTriggerTestBuilder"),
				OnPlayOutput, OnFinishedInput, AudioOutInputs, Result, EMetaSoundOutputAudioFormat::Mono, true);
			ASSERT_THAT(IsNotNull(Builder));
			UMetaSoundSource* OneShotMetaSound = Cast<UMetaSoundSource>(Builder->BuildNewMetaSound(
				MakeUniqueObjectName(GetTransientPackage(), UMetaSoundSource::StaticClass(), "SubsonicVisibleTriggerTestSource")).GetObject());
			ASSERT_THAT(IsNotNull(OneShotMetaSound));
			FActionStruct PlayOneShotMetaSound = MakePlayAction(OneShotMetaSound);
			PlayOneShotMetaSound.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.PlaybackMode = ESubsonicPlaybackMode::Loop;
			ASSERT_THAT(IsTrue(PlayOneShotMetaSound.Get().IsPropertyVisible(TriggerModeName)));

			// Any other plays until stopped, so the next play stops it: it shows neither.
			FActionStruct PlayMetaSound = MakePlayAction(NewObject<UMetaSoundSource>(GetTransientPackage()));
			ASSERT_THAT(IsFalse(PlayMetaSound.Get().IsPropertyVisible(TriggerModeName)));
			ASSERT_THAT(IsFalse(PlayMetaSound.Get().IsPropertyVisible(MaxCountName)));
			ASSERT_THAT(IsTrue(PlayMetaSound.Get().IsPropertyVisible(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context))));

			// Selector mode plays only waves.
			PlayMetaSound.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.Sounds.Mode = MakeMode<FSoundContainerMode_Random>();
			ASSERT_THAT(IsTrue(PlayMetaSound.Get().IsPropertyVisible(TriggerModeName)));
		}

		TEST_METHOD(PlaySourceSelectorWarnsAboutEntriesNoPlayPlays)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			FActionStruct Action = MakePlayAction(nullptr);
			FGeneratorSourcePlayContext& Context = Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context;
			Context.Sounds.Mode = MakeMode<FSoundContainerMode_Random>();
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("SoundContainer_NoPlayableEntries") }, ValidateAction(Action)));

			Context.Sounds.SoundData = { FSoundContainerEntry(), MakeEntry(NewObject<UMetaSoundSource>(GetTransientPackage())) };
			ASSERT_THAT(AreEqual(TArray<FString>{ TEXT("SoundContainer_NoPlayableEntries") }, ValidateAction(Action)));

			// An empty entry is never picked; a MetaSound would be, and is passed over.
			Context.Sounds.SoundData.Add(MakeEntry(MakeWave()));
			ASSERT_THAT(AreEqual((TArray<FString>{ TEXT("SoundContainer_EmptyEntries"), TEXT("SoundContainer_UnplayableEntries") }), ValidateAction(Action)));

			Context.Sounds.SoundData = { MakeEntry(MakeWave()), MakeEntry(MakeWave()) };
			ASSERT_THAT(AreEqual(0, ValidateAction(Action).Num()));

			// An entry whose wave a binding can supply is the play's to judge, so it counts as one a play can pick.
			Context.Sounds.SoundData = { FSoundContainerEntry() };
			Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().AddPropertyBinding("Wave", FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(0));
			ASSERT_THAT(AreEqual(0, ValidateAction(Action).Num()));
		}

		TEST_METHOD(ARenamedParameterTakesItsBindingsIntoTheContainerAlong)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const FName EventName = "TestEvent";
			ASSERT_THAT(IsNotNull(Definition.AddEvent(EventName)));
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			FActionStruct PlayAction = MakePlayAction(MakeWave());
			PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.ConformSoundsToMode();
			ActionDefinition->SetAction(MoveTemp(PlayAction));

			// A collection parameter driving the shared level and the first entry's fade-in, through the paths the card binds.
			const FName VolumePath = "Context.Sounds.ContainerData.Volume";
			const FName AttackPath = "Context.Sounds.SoundData[0].EntryData.AttackTime";
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			ASSERT_THAT(IsNotNull(Action));
			Action->AddPropertyBinding("Level", VolumePath);
			Action->AddPropertyBinding("Level", AttackPath);
			ASSERT_THAT(IsTrue(FindStaleBindings(Definition, Collection->GetHandle()).IsEmpty()));

			// Renamed, the parameter leaves both bindings stale, and is the one parameter that can take them.
			CollectionParameters.RemovePropertyByName("Level");
			CollectionParameters.AddProperty("Gain", EPropertyBagPropertyType::Float);
			const FStaleBindingsMap StaleBindings = FindStaleBindings(Definition, Collection->GetHandle());
			const TArray<FStalePropertyHandle>* StaleLevel = StaleBindings.Find("Level");
			ASSERT_THAT(IsNotNull(StaleLevel));
			ASSERT_THAT(AreEqual(2, StaleLevel->Num()));
			ASSERT_THAT(AreEqual(FName("Gain"), FindRenameCandidate(Definition, "Level", *StaleLevel)));

			// Rebinding, as the rename prompt's Yes does, moves both paths to the new name.
			FOnStaleBindingsDetected& OnStaleBindingsDetected = Definition.GetOnStaleBindingsDetectedDelegate();
			const FDelegateHandle RebindHandle = OnStaleBindingsDetected.AddLambda([](const FStaleBindingsMap&, EStaleBindingResponse& OutResponse)
			{
				OutResponse = EStaleBindingResponse::Rebind;
			});
			Definition.RemoveStaleBindings(Collection->GetHandle(), true /* bPromptRemoval */);
			OnStaleBindingsDetected.Remove(RebindHandle);

			const Core::FSubsonicEventActionDefinition* Rebound = Definition.FindAction(Core::FActionHandle{ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(Rebound));
			ASSERT_THAT(AreEqual(FName("Gain"), Rebound->GetAction().Get().GetBoundParameterForProperty(VolumePath)));
			ASSERT_THAT(AreEqual(FName("Gain"), Rebound->GetAction().Get().GetBoundParameterForProperty(AttackPath)));
		}

		TEST_METHOD(AWaveParameterRenamedInPlaceTakesItsBindingPastAnotherOfItsType)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const FName EventName = "TestEvent";
			ASSERT_THAT(IsNotNull(Definition.AddEvent(EventName)));
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			FActionStruct PlayAction = MakePlayAction(MakeWave());
			FSubsonicEventAction_GeneratorSourcePlay& Play = PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>();
			Play.Context.SetSoundMode(MakeMode<FSoundContainerMode_Random>());
			Play.Context.Sounds.SoundData.Add(MakeEntry(MakeWave()));
			ActionDefinition->SetAction(MoveTemp(PlayAction));

			// A collection wave parameter driving the second entry's wave, as the lane's bind button binds it, beside another
			// wave parameter bound nowhere.
			const FName WavePath = SoundContainer::MakeWavePropertyPath("Context.Sounds", 1);
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Wave", EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			CollectionParameters.AddProperty("Spare", EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			ASSERT_THAT(IsNotNull(Action));
			CA_ASSUME(Action);
			Action->AddPropertyBinding("Wave", WavePath);

			// The pass that finds no stale binding remembers the parameters' names.
			ASSERT_THAT(IsFalse(Definition.RemoveStaleBindings(Collection->GetHandle(), true /* bPromptRemoval */)));

			// Renamed in place, as the Variables tab renames it, the parameter leaves the binding stale. By type, both wave
			// parameters bound nowhere could take it; the ID the rename kept picks the renamed one.
			ASSERT_THAT(IsTrue(CollectionParameters.RenameProperty("Wave", "Footstep") == EPropertyBagAlterationResult::Success));
			const FStaleBindingsMap StaleBindings = FindStaleBindings(Definition, Collection->GetHandle());
			const TArray<FStalePropertyHandle>* StaleWave = StaleBindings.Find("Wave");
			ASSERT_THAT(IsNotNull(StaleWave));
			CA_ASSUME(StaleWave);
			ASSERT_THAT(AreEqual(1, StaleWave->Num()));
			ASSERT_THAT(AreEqual(FName("Footstep"), FindRenameCandidate(Definition, "Wave", *StaleWave)));

			// Rebinding, as the rename prompt's Yes does, moves the wave's binding to the new name.
			FOnStaleBindingsDetected& OnStaleBindingsDetected = Definition.GetOnStaleBindingsDetectedDelegate();
			const FDelegateHandle RebindHandle = OnStaleBindingsDetected.AddLambda([](const FStaleBindingsMap&, EStaleBindingResponse& OutResponse)
			{
				OutResponse = EStaleBindingResponse::Rebind;
			});
			Definition.RemoveStaleBindings(Collection->GetHandle(), true /* bPromptRemoval */);
			OnStaleBindingsDetected.Remove(RebindHandle);

			const Core::FSubsonicEventActionDefinition* Rebound = Definition.FindAction(Core::FActionHandle{ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(Rebound));
			CA_ASSUME(Rebound);
			ASSERT_THAT(AreEqual(FName("Footstep"), Rebound->GetAction().Get().GetBoundParameterForProperty(WavePath)));
		}

		TEST_METHOD(AVariablesTabRenameOfAPublicCollectionWaveKeepsItsBindingAndAccess)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const FName EventName = "TestEvent";
			ASSERT_THAT(IsNotNull(Definition.AddEvent(EventName)));
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			FActionStruct PlayAction = MakePlayAction(MakeWave());
			PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.ConformSoundsToMode();
			ActionDefinition->SetAction(MoveTemp(PlayAction));

			// A collection wave parameter driving the lane's wave, beside another wave parameter bound nowhere, so only the
			// ID the rename keeps tells which one was renamed.
			const FName WavePath = SoundContainer::MakeWavePropertyPath("Context.Sounds", 0);
			FSubsonicParameterStore& Store = Definition.GetMutableParameters();
			Store.GetParameters().AddProperty("Wave", EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			Store.GetParameters().AddProperty("Spare", EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			ASSERT_THAT(IsNotNull(Action));
			CA_ASSUME(Action);
			Action->AddPropertyBinding("Wave", WavePath);
			Store.SetMemberAccess("Wave", ESubsonicMemberAccess::Public);

			// The pass the editor runs as it opens remembers the parameters' names.
			Definition.RemoveStaleBindings(Collection->GetHandle());

			// The rename reaches the stale-binding prompt, whose Yes moves the binding to the new name.
			int32 NumPrompts = 0;
			FOnStaleBindingsDetected& OnStaleBindingsDetected = Definition.GetOnStaleBindingsDetectedDelegate();
			const FDelegateHandle RebindHandle = OnStaleBindingsDetected.AddLambda([&NumPrompts](const FStaleBindingsMap&, EStaleBindingResponse& OutResponse)
			{
				++NumPrompts;
				OutResponse = EStaleBindingResponse::Rebind;
			});
			FProperty* StoreProperty = Core::FSubsonicEventCollectionDefinition::StaticStruct()->FindPropertyByName(Core::FSubsonicEventCollectionDefinition::GetParametersPropertyName());
			ASSERT_THAT(IsNotNull(StoreProperty));
			const TArray<FProperty*> PathToStore = { StoreProperty };
			RenameAsTheVariablesTabDoes(*Collection, Store, PathToStore, "Wave", "Footstep");
			OnStaleBindingsDetected.Remove(RebindHandle);

			ASSERT_THAT(AreEqual(1, NumPrompts));
			const Core::FSubsonicEventActionDefinition* Rebound = Definition.FindAction(Core::FActionHandle{ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(Rebound));
			CA_ASSUME(Rebound);
			ASSERT_THAT(AreEqual(FName("Footstep"), Rebound->GetAction().Get().GetBoundParameterForProperty(WavePath)));

			// The parameter stays Public under its new name, so a cook keeps it.
			ASSERT_THAT(IsTrue(Store.GetMemberAccess("Footstep") == ESubsonicMemberAccess::Public));
			ASSERT_THAT(IsTrue(Store.GetMemberAccess("Wave") == ESubsonicMemberAccess::Private));

			// An undo restores the old name, its binding and its access level together, as the transaction holds them, and the
			// parameter stays Public: the stores take the names as they stand rather than read the undo as a rename back.
			Store.SetMemberAccess("Footstep", ESubsonicMemberAccess::Private);
			TArray<FPropertyBagPropertyDesc> Descs(Store.GetParameters().GetPropertyBagStruct()->GetPropertyDescs());
			for (FPropertyBagPropertyDesc& Desc : Descs)
			{
				if (Desc.Name == "Footstep")
				{
					Desc.Name = "Wave";
				}
			}
			Store.GetParameters().MigrateToNewBagStruct(UPropertyBag::GetOrCreateFromDescs(Descs));
			Store.SetMemberAccess("Wave", ESubsonicMemberAccess::Public);
			Core::FSubsonicEventActionDefinition* UndoneDefinition = Definition.FindMutableAction(Core::FActionHandle{ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(UndoneDefinition));
			CA_ASSUME(UndoneDefinition);
			Core::FSubsonicEventActionBase* UndoneAction = UndoneDefinition->GetMutableActionBase();
			ASSERT_THAT(IsNotNull(UndoneAction));
			CA_ASSUME(UndoneAction);
			UndoneAction->RemovePropertyBinding(WavePath);
			UndoneAction->AddPropertyBinding("Wave", WavePath);
			UObject& CollectionObject = *Collection;
			CollectionObject.PostEditUndo();
			ASSERT_THAT(IsTrue(Store.GetMemberAccess("Wave") == ESubsonicMemberAccess::Public));
			ASSERT_THAT(AreEqual(FName("Wave"), UndoneAction->GetBoundParameterForProperty(WavePath)));
		}

		TEST_METHOD(AVariablesTabRenameOfAnEventContainerRebindsTheWholeContainer)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const FName EventName = "TestEvent";
			Core::FSubsonicEvent* Event = Definition.AddEvent(EventName);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			FActionStruct PlayAction = MakePlayAction(MakeWave());
			PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context.ConformSoundsToMode();
			ActionDefinition->SetAction(MoveTemp(PlayAction));

			// An event container parameter supplying the whole container, beside another container parameter bound nowhere.
			const FName ContainerPath = "Context.Sounds";
			FSubsonicParameterStore& Store = GetEventParameters(*Event);
			Store.GetParameters().AddProperty("Sounds", EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct());
			Store.GetParameters().AddProperty("Spare", EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct());
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			ASSERT_THAT(IsNotNull(Action));
			CA_ASSUME(Action);
			Action->AddPropertyBinding("Sounds", ContainerPath);
			Definition.RemoveStaleBindings(Collection->GetHandle());

			// The event's store sits in the Events map, whose element the chain leaves out, as the Details view builds it.
			int32 NumPrompts = 0;
			FOnStaleBindingsDetected& OnStaleBindingsDetected = Definition.GetOnStaleBindingsDetectedDelegate();
			const FDelegateHandle RebindHandle = OnStaleBindingsDetected.AddLambda([&NumPrompts](const FStaleBindingsMap&, EStaleBindingResponse& OutResponse)
			{
				++NumPrompts;
				OutResponse = EStaleBindingResponse::Rebind;
			});
			FProperty* EventsProperty = Core::FSubsonicEventCollectionDefinition::StaticStruct()->FindPropertyByName(Core::FSubsonicEventCollectionDefinition::GetEventsPropertyName());
			FProperty* StoreProperty = Core::FSubsonicEvent::StaticStruct()->FindPropertyByName(Core::FSubsonicEvent::GetParametersPropertyName());
			ASSERT_THAT(IsNotNull(EventsProperty));
			ASSERT_THAT(IsNotNull(StoreProperty));
			const TArray<FProperty*> PathToStore = { EventsProperty, StoreProperty };
			RenameAsTheVariablesTabDoes(*Collection, Store, PathToStore, "Sounds", "Footsteps");
			OnStaleBindingsDetected.Remove(RebindHandle);

			ASSERT_THAT(AreEqual(1, NumPrompts));
			const Core::FSubsonicEventActionDefinition* Rebound = Definition.FindAction(Core::FActionHandle{ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(Rebound));
			CA_ASSUME(Rebound);
			ASSERT_THAT(AreEqual(FName("Footsteps"), Rebound->GetAction().Get().GetBoundParameterForProperty(ContainerPath)));
		}

		TEST_METHOD(ARenameFindsItsParameterOnlyWhereTheBindingCanReadIt)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			const FName EventName = "Bound";
			const FName OtherEventName = "Other";
			USubsonicEventCollection* Collection = MakeCollectionWithPlaySources({ EventName, OtherEventName });
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			const Core::FEventHandle OtherEventHandle{ .Collection = Collection->GetHandle(), .EventName = OtherEventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			Core::FSubsonicEvent* OtherEvent = Definition.FindMutableEvent(OtherEventHandle);
			ASSERT_THAT(IsNotNull(Event));
			ASSERT_THAT(IsNotNull(OtherEvent));

			// An event parameter drives a nested value; another event has a parameter of the same type, unbound.
			const FName VolumePath = "Context.Sounds.ContainerData.Volume";
			FInstancedPropertyBag& EventParameters = GetEventParameters(*Event).GetParameters();
			EventParameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			GetEventParameters(*OtherEvent).GetParameters().AddProperty("Elsewhere", EPropertyBagPropertyType::Float);
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction({ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(ActionDefinition));
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Level", VolumePath);

			// Removed, the parameter has no candidate: the other event's is one this action cannot read.
			EventParameters.RemovePropertyByName("Level");
			FStaleBindingsMap StaleBindings = FindStaleBindings(Definition, Collection->GetHandle());
			ASSERT_THAT(IsNotNull(StaleBindings.Find("Level")));
			ASSERT_THAT(IsTrue(FindRenameCandidate(Definition, "Level", StaleBindings["Level"]).IsNone()));

			// Renamed within its own event, it is found there.
			EventParameters.AddProperty("Gain", EPropertyBagPropertyType::Float);
			StaleBindings = FindStaleBindings(Definition, Collection->GetHandle());
			ASSERT_THAT(AreEqual(FName("Gain"), FindRenameCandidate(Definition, "Level", StaleBindings["Level"])));

			// A removed collection parameter bound in both events takes no event's parameter, which the other event's
			// actions could not read.
			EventParameters.RemovePropertyByName("Gain");
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Shared", EPropertyBagPropertyType::Float);
			Core::FSubsonicEventActionDefinition* OtherActionDefinition = Definition.FindMutableAction({ .Event = OtherEventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(OtherActionDefinition));
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Shared", "Context.Sounds.SoundData[0].EntryData.AttackTime");
			OtherActionDefinition->GetMutableActionBase()->AddPropertyBinding("Shared", VolumePath);
			CollectionParameters.RemovePropertyByName("Shared");
			EventParameters.AddProperty("OnlyHere", EPropertyBagPropertyType::Float);
			StaleBindings = FindStaleBindings(Definition, Collection->GetHandle());
			ASSERT_THAT(IsNotNull(StaleBindings.Find("Shared")));
			ASSERT_THAT(IsTrue(FindRenameCandidate(Definition, "Shared", StaleBindings["Shared"]).IsNone()));
		}

		TEST_METHOD(ARenameFindsACollectionParameterPastAnEventOneOfAnotherType)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Collection = MakeCollectionWithPlaySources({ EventName });
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction({ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(Event));
			ASSERT_THAT(IsNotNull(ActionDefinition));

			// A collection float takes over a removed parameter's float binding even where the event defines that name as a
			// type that cannot drive it, as the binding reads past that one to the collection's.
			const FName VolumePath = "Context.Sounds.ContainerData.Volume";
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Level", VolumePath);
			CollectionParameters.RemovePropertyByName("Level");
			CollectionParameters.AddProperty("Gain", EPropertyBagPropertyType::Float);
			GetEventParameters(*Event).GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Object, UObject::StaticClass());

			const FStaleBindingsMap StaleBindings = FindStaleBindings(Definition, Collection->GetHandle());
			ASSERT_THAT(IsNotNull(StaleBindings.Find("Level")));
			ASSERT_THAT(AreEqual(FName("Gain"), FindRenameCandidate(Definition, "Level", StaleBindings["Level"])));
		}

		TEST_METHOD(ABindingReadsPastAnEventParameterThatCannotDriveIt)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Collection = MakeCollectionWithPlaySources({ EventName });
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction({ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(Event));
			ASSERT_THAT(IsNotNull(ActionDefinition));

			// The event's object Gain cannot drive a float, so a float bound to Gain reads the collection's, as the runtime
			// reads it: the binding is not stale, and binding copies the collection's value into the field.
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Gain", EPropertyBagPropertyType::Float);
			ASSERT_THAT(IsTrue(CollectionParameters.SetValueFloat("Gain", -9.0f) == EPropertyBagResult::Success));
			GetEventParameters(*Event).GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Object, UObject::StaticClass());
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Gain", "Context.Sounds.ContainerData.Volume");
			ASSERT_THAT(IsTrue(FindStaleBindings(Definition, Collection->GetHandle()).IsEmpty()));

			Definition.BindAllParameters();
			const FSubsonicEventAction_GeneratorSourcePlay* Play = ActionDefinition->GetAction().GetPtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			const FSoundContainerPlaybackData* Shared = Play->Context.Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			ASSERT_THAT(IsNotNull(Shared));
			ASSERT_THAT(IsNear(-9.0f, Shared->Volume, UE_KINDA_SMALL_NUMBER));
		}

		TEST_METHOD(ACollectionParameterOfAnotherTypeHidesAnAncestorsOnlyWhenPublic)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Parent = NewObject<USubsonicEventCollection>(GetTransientPackage());
			USubsonicEventCollection* Collection = MakeCollectionWithPlaySources({ EventName });
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction({ .Event = { .Collection = Collection->GetHandle(), .EventName = EventName }, .Index = 0 });
			ASSERT_THAT(IsNotNull(ActionDefinition));

			// A float bound to the ancestor's float Gain, public, as a cooked build keeps it, reads it: the binding is not stale.
			FInstancedPropertyBag& AncestorParameters = Parent->GetMutableDefinition().GetMutableParameters().GetParameters();
			AncestorParameters.AddProperty("Gain", EPropertyBagPropertyType::Float);
			Parent->GetMutableDefinition().GetMutableParameters().SetMemberAccess("Gain", ESubsonicMemberAccess::Public);
			ASSERT_THAT(IsTrue(AncestorParameters.SetValueFloat("Gain", -9.0f) == EPropertyBagResult::Success));
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Gain", "Context.Sounds.ContainerData.Volume");
			ASSERT_THAT(IsTrue(FindStaleBindings(Definition, Collection->GetHandle()).IsEmpty()));

			// The collection's own object Gain, private as a new parameter is, is passed over, as a cooked build strips it:
			// the binding still reads the ancestor's, and binding copies that value into the field.
			FSubsonicParameterStore& CollectionStore = Definition.GetMutableParameters();
			CollectionStore.GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Object, UObject::StaticClass());
			ASSERT_THAT(IsTrue(FindStaleBindings(Definition, Collection->GetHandle()).IsEmpty()));
			Definition.BindAllParameters();
			const FSubsonicEventAction_GeneratorSourcePlay* Play = ActionDefinition->GetAction().GetPtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			const FSoundContainerPlaybackData* Shared = Play->Context.Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			ASSERT_THAT(IsNotNull(Shared));
			ASSERT_THAT(IsNear(-9.0f, Shared->Volume, UE_KINDA_SMALL_NUMBER));

			// Made public, it is the one parameter of the name a cooked build keeps, and it cannot drive the field.
			CollectionStore.SetMemberAccess("Gain", ESubsonicMemberAccess::Public);
			ASSERT_THAT(IsNotNull(FindStaleBindings(Definition, Collection->GetHandle()).Find("Gain")));
		}

		TEST_METHOD(ABindingInsideABoundStructSeedsItsOwnValue)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Collection = MakeCollectionWithPlaySources({ EventName });
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction({ .Event = { .Collection = Collection->GetHandle(), .EventName = EventName }, .Index = 0 });
			ASSERT_THAT(IsNotNull(ActionDefinition));

			// An instanced struct parameter for the shared values, and a float for the level alone.
			FSoundContainerPlaybackData SharedValues;
			SharedValues.Volume = -6.0f;
			SharedValues.PitchShift = 3.0f;
			const FInstancedStruct SharedValue = FInstancedStruct::Make(SharedValues);
			FInstancedPropertyBag& Parameters = Definition.GetMutableParameters().GetParameters();
			Parameters.AddProperty("Shared", EPropertyBagPropertyType::Struct, FInstancedStruct::StaticStruct());
			Parameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			ASSERT_THAT(IsTrue(Parameters.SetValueStruct("Shared", FConstStructView(FInstancedStruct::StaticStruct(), reinterpret_cast<const uint8*>(&SharedValue))) == EPropertyBagResult::Success));
			ASSERT_THAT(IsTrue(Parameters.SetValueFloat("Level", -12.0f) == EPropertyBagResult::Success));

			// The level bound first and the struct after: binding seeds the struct, then the level inside it, as a play reads
			// them, so the authored values are the ones that play.
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			Action->AddPropertyBinding("Level", "Context.Sounds.ContainerData.Volume");
			Action->AddPropertyBinding("Shared", "Context.Sounds.ContainerData");
			Definition.BindAllParameters();
			const FSubsonicEventAction_GeneratorSourcePlay* Play = ActionDefinition->GetAction().GetPtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			const FSoundContainerPlaybackData* Seeded = Play->Context.Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			ASSERT_THAT(IsNotNull(Seeded));
			ASSERT_THAT(IsNear(-12.0f, Seeded->Volume, UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(3.0f, Seeded->PitchShift, UE_KINDA_SMALL_NUMBER));
		}

		TEST_METHOD(ARenameNeverTakesBindingsToAParameterAnEventOneComesBefore)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Collection = MakeCollectionWithPlaySources({ EventName });
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = EventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction({ .Event = EventHandle, .Index = 0 });
			ASSERT_THAT(IsNotNull(Event));
			ASSERT_THAT(IsNotNull(ActionDefinition));

			// A collection float renamed to a name the event defines as a float of its own: under the new name the bindings
			// would read the event's, so the rename finds no candidate rather than misbind them.
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Level", "Context.Sounds.ContainerData.Volume");
			GetEventParameters(*Event).GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Float);
			CollectionParameters.RemovePropertyByName("Level");
			CollectionParameters.AddProperty("Gain", EPropertyBagPropertyType::Float);

			const FStaleBindingsMap StaleBindings = FindStaleBindings(Definition, Collection->GetHandle());
			ASSERT_THAT(IsNotNull(StaleBindings.Find("Level")));
			ASSERT_THAT(IsTrue(FindRenameCandidate(Definition, "Level", StaleBindings["Level"]).IsNone()));

			// A collection float the event's own comes before is no candidate, so it leaves a new one the only candidate.
			CollectionParameters.AddProperty("New", EPropertyBagPropertyType::Float);
			ASSERT_THAT(AreEqual(FName("New"), FindRenameCandidate(Definition, "Level", StaleBindings["Level"])));
		}

		TEST_METHOD(ABindingInsideABoundStructSetsItsOwnField)
		{
			// An instanced struct parameter for the shared values, and a float for the level alone.
			FSoundContainerPlaybackData SharedValues;
			SharedValues.Volume = -6.0f;
			SharedValues.PitchShift = 3.0f;
			const FInstancedStruct SharedValue = FInstancedStruct::Make(SharedValues);
			FSubsonicParameterStore Store;
			FInstancedPropertyBag& Parameters = Store.GetParameters();
			Parameters.AddProperty("Shared", EPropertyBagPropertyType::Struct, FInstancedStruct::StaticStruct());
			Parameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			ASSERT_THAT(IsTrue(Parameters.SetValueStruct("Shared", FConstStructView(FInstancedStruct::StaticStruct(), reinterpret_cast<const uint8*>(&SharedValue))) == EPropertyBagResult::Success));
			ASSERT_THAT(IsTrue(Parameters.SetValueFloat("Level", -12.0f) == EPropertyBagResult::Success));

			// The level's own binding sets it whichever binding came first, and the rest comes from the struct's, as Play
			// Source's Execute resolves its container.
			const FName SharedPath = "Sounds.ContainerData";
			const FName LevelPath = "Sounds.ContainerData.Volume";
			for (const bool bLevelFirst : { true, false })
			{
				FSubsonicResolveTestAction Action;
				Action.AddPropertyBinding(bLevelFirst ? FName("Level") : FName("Shared"), bLevelFirst ? LevelPath : SharedPath);
				Action.AddPropertyBinding(bLevelFirst ? FName("Shared") : FName("Level"), bLevelFirst ? SharedPath : LevelPath);

				Core::FExecutorContext Context;
				Context.ParameterStores.Add(&Store);
				Context.ActionScriptStruct = FSubsonicResolveTestAction::StaticStruct();
				const FSoundContainer Sounds = Action.ResolveSounds(Context);
				const FSoundContainerPlaybackData* Resolved = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
				ASSERT_THAT(IsNotNull(Resolved));
				ASSERT_THAT(IsNear(-12.0f, Resolved->Volume, UE_KINDA_SMALL_NUMBER));
				ASSERT_THAT(IsNear(3.0f, Resolved->PitchShift, UE_KINDA_SMALL_NUMBER));
			}
		}

		TEST_METHOD(ABindingOnTheWholeContainerSuppliesItUnderItsSharedValuesOwnBindings)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			// A container parameter of two waves that loop, picked at random, and a float for the level alone.
			USoundWave* FirstWave = MakeWave();
			USoundWave* SecondWave = MakeWave();
			FSoundContainer BoundSounds;
			BoundSounds.Mode = MakeMode<FSoundContainerMode_Random>();
			BoundSounds.SoundData = { MakeEntry(FirstWave), MakeEntry(SecondWave) };
			BoundSounds.ContainerData.InitializeAs<FSoundContainerPlaybackData>();
			BoundSounds.PlaybackMode = ESubsonicPlaybackMode::Loop;
			FSubsonicParameterStore Store;
			FInstancedPropertyBag& Parameters = Store.GetParameters();
			Parameters.AddProperty("Sounds", EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct());
			Parameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			ASSERT_THAT(IsTrue(Parameters.SetValueStruct("Sounds", FConstStructView::Make(BoundSounds)) == EPropertyBagResult::Success));
			ASSERT_THAT(IsTrue(Parameters.SetValueFloat("Level", -12.0f) == EPropertyBagResult::Success));

			// The action's own container plays one wave once. The binding on the whole container supplies the parameter's
			// entries, mode and playback mode in its place, and the level's own binding sets the level over it.
			FSubsonicResolveTestAction Action;
			Action.Sounds.SoundData = { MakeEntry(MakeWave()) };
			Action.AddPropertyBinding("Level", "Sounds.ContainerData.Volume");
			Action.AddPropertyBinding("Sounds", "Sounds");

			Core::FExecutorContext Context;
			Context.ParameterStores.Add(&Store);
			Context.ActionScriptStruct = FSubsonicResolveTestAction::StaticStruct();
			const FSoundContainer Sounds = Action.ResolveSounds(Context);
			ASSERT_THAT(AreEqual(2, Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(Sounds.SoundData[0].SoundWave.Get() == FirstWave));
			ASSERT_THAT(IsTrue(Sounds.SoundData[1].SoundWave.Get() == SecondWave));
			ASSERT_THAT(IsTrue(Sounds.IsMode<FSoundContainerMode_Random>()));
			ASSERT_THAT(IsTrue(Sounds.PlaybackMode == ESubsonicPlaybackMode::Loop));
			const FSoundContainerPlaybackData* Shared = Sounds.ContainerData.GetPtr<FSoundContainerPlaybackData>();
			ASSERT_THAT(IsNotNull(Shared));
			ASSERT_THAT(IsNear(-12.0f, Shared->Volume, UE_KINDA_SMALL_NUMBER));
		}

		TEST_METHOD(ATopLevelFieldReadsEveryParameterTheBindingGateLetsDriveIt)
		{
			using namespace Core::BindingUtils;

			// A parameter of the other real width for each real field, an object for the soft wave, and an integer of the
			// other width for the integer field.
			USoundWave* Wave = NewObject<USoundWave>(GetTransientPackage());
			FSubsonicParameterStore Store;
			FInstancedPropertyBag& Parameters = Store.GetParameters();
			Parameters.AddProperty("Double", EPropertyBagPropertyType::Double);
			Parameters.AddProperty("Float", EPropertyBagPropertyType::Float);
			Parameters.AddProperty("Object", EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			Parameters.AddProperty("Int64", EPropertyBagPropertyType::Int64);
			ASSERT_THAT(IsTrue(Parameters.SetValueDouble("Double", -6.5) == EPropertyBagResult::Success));
			ASSERT_THAT(IsTrue(Parameters.SetValueFloat("Float", 0.25f) == EPropertyBagResult::Success));
			ASSERT_THAT(IsTrue(Parameters.SetValueObject("Object", Wave) == EPropertyBagResult::Success));
			ASSERT_THAT(IsTrue(Parameters.SetValueInt64("Int64", 7) == EPropertyBagResult::Success));

			FSubsonicTopLevelReadTestAction Action;
			Action.Level = 1.0f;
			Action.Precise = 1.0;
			Action.Count = 1;
			const TPair<FName, FName> Bindings[] = { { "Double", "Level" }, { "Float", "Precise" }, { "Object", "Wave" }, { "Int64", "Count" } };
			for (const TPair<FName, FName>& Binding : Bindings)
			{
				Action.AddPropertyBinding(Binding.Key, Binding.Value);
			}

			// The gate lets every pair but the integers bind, as the binding menu, seeding and stale detection see them.
			for (const TPair<FName, FName>& Binding : Bindings)
			{
				const FPropertyBagPropertyDesc* Desc = Store.FindPropertyDescByName(Binding.Key);
				const FProperty* Field = FSubsonicTopLevelReadTestAction::StaticStruct()->FindPropertyByName(Binding.Value);
				ASSERT_THAT(IsTrue(Desc && Desc->CachedProperty && Field));
				CA_ASSUME(Desc && Field);
				ASSERT_THAT(AreEqual(Binding.Key != FName("Int64"), ArePropertiesBindingCompatible(Desc->CachedProperty, Field)));
			}

			// The read takes the same pairs, converted, as it does for a field nested in a UStruct, and leaves the integer
			// its authored value.
			Core::FExecutorContext Context;
			Context.ParameterStores.Add(&Store);
			Context.ActionScriptStruct = FSubsonicTopLevelReadTestAction::StaticStruct();
			ASSERT_THAT(IsNear(-6.5f, Action.Resolve<float>(Context, "Level"), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.25, Action.Resolve<double>(Context, "Precise"))));
			ASSERT_THAT(IsTrue(Action.Resolve<TSoftObjectPtr<USoundWave>>(Context, "Wave").Get() == Wave));
			ASSERT_THAT(AreEqual(1, Action.Resolve<int32>(Context, "Count")));
		}

		TEST_METHOD(AFixedSizeArrayFieldTakesNoBinding)
		{
			using namespace Core::BindingUtils;

			// One object parameter, which holds one value, offered to fields that each hold two.
			USoundWave* Wave = NewObject<USoundWave>(GetTransientPackage());
			FSubsonicParameterStore Store;
			FInstancedPropertyBag& Parameters = Store.GetParameters();
			Parameters.AddProperty("Object", EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			ASSERT_THAT(IsTrue(Parameters.SetValueObject("Object", Wave) == EPropertyBagResult::Success));
			const FPropertyBagPropertyDesc* Desc = Store.FindPropertyDescByName("Object");
			ASSERT_THAT(IsTrue(Desc && Desc->CachedProperty));
			CA_ASSUME(Desc && Desc->CachedProperty);
			const void* ParameterAddress = Desc->CachedProperty->ContainerPtrToValuePtr<const void>(Store.GetConstParameters().GetValue().GetMemory());

			Core::FExecutorContext Context;
			Context.ParameterStores.Add(&Store);
			Context.ActionScriptStruct = FSubsonicTopLevelReadTestAction::StaticStruct();

			FSubsonicTopLevelReadTestAction Action;
			ASSERT_THAT(IsTrue(Action.Waves[0] == nullptr && Action.Waves[1] == nullptr && Action.SoftWaves[0].IsNull() && Action.SoftWaves[1].IsNull()));

			for (const FName FieldName : { FName("Waves"), FName("SoftWaves") })
			{
				const FProperty* Field = FSubsonicTopLevelReadTestAction::StaticStruct()->FindPropertyByName(FieldName);
				ASSERT_THAT(IsTrue(Field && Field->ArrayDim == 2));
				CA_ASSUME(Field);
				void* FieldAddress = Field->ContainerPtrToValuePtr<void>(&Action);

				// The gate refuses the pair, so the binding menu, seeding and stale detection leave the field alone, and
				// neither the conversion nor the runtime read copies the one value over the field's two.
				ASSERT_THAT(IsFalse(ArePropertiesBindingCompatible(Desc->CachedProperty, Field)));
				ASSERT_THAT(IsFalse(CopyCompatibleValue(Desc->CachedProperty, ParameterAddress, Field, FieldAddress)));
				ASSERT_THAT(IsFalse(CopyBoundParameter(Context, "Object", *Field, FieldAddress)));
			}

			// Nor does a pointer read take one as a single value.
			ASSERT_THAT(IsFalse(IsPropertyCompatibleWithType<TObjectPtr<USoundWave>>(FSubsonicTopLevelReadTestAction::StaticStruct()->FindPropertyByName("Waves"))));
			ASSERT_THAT(IsFalse(IsPropertyCompatibleWithType<TSoftObjectPtr<USoundWave>>(FSubsonicTopLevelReadTestAction::StaticStruct()->FindPropertyByName("SoftWaves"))));
			ASSERT_THAT(IsTrue(Action.Waves[0] == nullptr && Action.Waves[1] == nullptr && Action.SoftWaves[0].IsNull() && Action.SoftWaves[1].IsNull()));
		}

		TEST_METHOD(TwoRenamedParametersBothRebindToTheNameTheyShare)
		{
			using namespace GeneratorSourceActionsTestPrivate;
			using namespace Core::BindingUtils;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Collection = MakeCollectionWithPlaySources({ EventName });
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const Core::FActionHandle ActionHandle{ .Event = { .Collection = Collection->GetHandle(), .EventName = EventName }, .Index = 0 };

			// Two collection parameters, each driving a nested value, replaced by one that can take both.
			const FName VolumePath = "Context.Sounds.ContainerData.Volume";
			const FName AttackPath = "Context.Sounds.SoundData[0].EntryData.AttackTime";
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Level", EPropertyBagPropertyType::Float);
			CollectionParameters.AddProperty("Fade", EPropertyBagPropertyType::Float);
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction(ActionHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Level", VolumePath);
			ActionDefinition->GetMutableActionBase()->AddPropertyBinding("Fade", AttackPath);
			CollectionParameters.RemovePropertyByName("Level");
			CollectionParameters.RemovePropertyByName("Fade");
			CollectionParameters.AddProperty("Gain", EPropertyBagPropertyType::Float);

			// The targets are found before either binding moves, so the second is not lost to the first.
			FOnStaleBindingsDetected& OnStaleBindingsDetected = Definition.GetOnStaleBindingsDetectedDelegate();
			const FDelegateHandle RebindHandle = OnStaleBindingsDetected.AddLambda([](const FStaleBindingsMap&, EStaleBindingResponse& OutResponse)
			{
				OutResponse = EStaleBindingResponse::Rebind;
			});
			Definition.RemoveStaleBindings(Collection->GetHandle(), true /* bPromptRemoval */);
			OnStaleBindingsDetected.Remove(RebindHandle);

			const Core::FSubsonicEventActionDefinition* Rebound = Definition.FindAction(ActionHandle);
			ASSERT_THAT(IsNotNull(Rebound));
			ASSERT_THAT(AreEqual(FName("Gain"), Rebound->GetAction().Get().GetBoundParameterForProperty(VolumePath)));
			ASSERT_THAT(AreEqual(FName("Gain"), Rebound->GetAction().Get().GetBoundParameterForProperty(AttackPath)));
		}

		TEST_METHOD(ASelectorAtItsMaxCountLoadsNoPick)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			// A pick plays only through a generator source on an audio device, and a process run with -nosound has none.
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (!DeviceManager || !DeviceManager->GetMainAudioDeviceHandle().IsValid())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Source to play on; skipping."));
				return;
			}

			// A wave nothing has loaded, for a binding to supply.
			FSoftObjectPath UnloadedPath;
			for (const TCHAR* Path : { TEXT("/Engine/EditorSounds/GamePreview/EjectFromPlayer.EjectFromPlayer"), TEXT("/Engine/EditorSounds/GamePreview/PossessPlayer.PossessPlayer"), TEXT("/Engine/EditorSounds/GamePreview/EndSimulate.EndSimulate") })
			{
				if (!FSoftObjectPath(Path).ResolveObject())
				{
					UnloadedPath = FSoftObjectPath(Path);
					break;
				}
			}
			if (UnloadedPath.IsNull())
			{
				TestRunner->AddWarning(TEXT("Every wave this test could supply is loaded already; skipping."));
				return;
			}

			// A selector of one wave that plays once, one at a time, whose wave a binding can replace.
			USoundWave* Wave = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing"));
			ASSERT_THAT(IsNotNull(Wave));
			const FName EventName = "TestEvent";
			const FName SourceName = "MaxCountSource";
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(EventName);
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction({ .Collection = Collection->GetHandle(), .EventName = EventName });
			ASSERT_THAT(IsNotNull(ActionDefinition));
			CA_ASSUME(ActionDefinition);
			FActionStruct PlayAction = MakePlayAction(Wave);
			FSubsonicEventAction_GeneratorSourcePlay& Play = PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>();
			Play.SetAudioHandleName(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Handle), SourceName);
			Play.Context.SetSoundMode(MakeMode<FSoundContainerMode_Random>());
			Play.Context.Sounds.LoadBehavior = ESubsonicSoundContainerLoadBehavior::OnExecution;
			Play.MaxCount = 1;
			Play.AddPropertyBinding("Wave", FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(0));
			ActionDefinition->SetAction(MoveTemp(PlayAction));
			Definition.SyncAudioHandles();

			// The event's Public Wave, whose default is the authored wave, takes the wave an execution passes.
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent({ .Collection = Collection->GetHandle(), .EventName = EventName });
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			FSubsonicParameterStore& EventParameters = GetEventParameters(*Event);
			EventParameters.GetParameters().AddProperty("Wave", EPropertyBagPropertyType::SoftObject, USoundWave::StaticClass());
			ASSERT_THAT(IsTrue(EventParameters.GetParameters().SetValueSoftPath("Wave", FSoftObjectPath(Wave)) == EPropertyBagResult::Success));
			EventParameters.SetMemberAccess("Wave", ESubsonicMemberAccess::Public);

			FActorTestSpawner Spawner;
			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			const Core::FExecutorScopeKey ScopeKey(Host.GetExecutor()->GetExecutor());
			USubsonicGeneratorSourceDataStore* DataStore = FindDeviceSubsystem<USubsonicGeneratorSourceDataStore>(ScopeKey);
			ASSERT_THAT(IsNotNull(DataStore));
			CA_ASSUME(DataStore);

			// The authored wave plays and fills the name.
			Host.GetExecutor()->ExecuteEvent(EventName, FSubsonicParameterStore());
			if (DataStore->ReleaseFinishedAndCountPlaying(ScopeKey, SourceName) != 1)
			{
				TestRunner->AddWarning(TEXT("The audio device started no generator source for Play Source; skipping."));
				return;
			}

			// At its Max Count, the name refuses the bound wave without loading it.
			FSubsonicParameterStore Parameters;
			Parameters.GetParameters().AddProperty("Wave", EPropertyBagPropertyType::SoftObject, USoundWave::StaticClass());
			ASSERT_THAT(IsTrue(Parameters.GetParameters().SetValueSoftPath("Wave", UnloadedPath) == EPropertyBagResult::Success));
			TestRunner->AddExpectedMessagePlain(TEXT("which is its Max Count"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			Host.GetExecutor()->ExecuteEvent(EventName, Parameters);
			ASSERT_THAT(IsNull(UnloadedPath.ResolveObject()));
			ASSERT_THAT(AreEqual(1, DataStore->ReleaseFinishedAndCountPlaying(ScopeKey, SourceName)));
		}

		TEST_METHOD(StealStopsTheOldestSourcesToMakeRoom)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			// A play reaches a generator source only on an audio device, and a process run with -nosound has none.
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (!DeviceManager || !DeviceManager->GetMainAudioDeviceHandle().IsValid())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Source to play on; skipping."));
				return;
			}

			// Two events play the same wave once on one name under Steal: Fill at a Max Count of 2, and Steal at 1.
			USoundWave* Wave = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing"));
			ASSERT_THAT(IsNotNull(Wave));
			const FName SourceName = "StealSource";
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const auto AddStealPlay = [Collection, Wave, SourceName, &Definition](const FName EventName, const int32 MaxCount)
			{
				Definition.AddEvent(EventName);
				Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction({ .Collection = Collection->GetHandle(), .EventName = EventName });
				if (!ActionDefinition)
				{
					return false;
				}

				FActionStruct PlayAction = MakePlayAction(Wave);
				FSubsonicEventAction_GeneratorSourcePlay& Play = PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>();
				Play.SetAudioHandleName(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Handle), SourceName);
				Play.TriggerMode = ESubsonicTriggerMode::Steal;
				Play.MaxCount = MaxCount;
				ActionDefinition->SetAction(MoveTemp(PlayAction));
				return true;
			};
			ASSERT_THAT(IsTrue(AddStealPlay("Fill", 2)));
			ASSERT_THAT(IsTrue(AddStealPlay("Steal", 1)));
			Definition.SyncAudioHandles();

			FActorTestSpawner Spawner;
			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			const Core::FExecutorScopeKey ScopeKey(Host.GetExecutor()->GetExecutor());
			USubsonicGeneratorSourceDataStore* DataStore = FindDeviceSubsystem<USubsonicGeneratorSourceDataStore>(ScopeKey);
			ASSERT_THAT(IsNotNull(DataStore));
			CA_ASSUME(DataStore);

			// Two plays fill the name.
			Host.GetExecutor()->ExecuteEvent("Fill", FSubsonicParameterStore());
			Host.GetExecutor()->ExecuteEvent("Fill", FSubsonicParameterStore());
			if (DataStore->ReleaseFinishedAndCountPlaying(ScopeKey, SourceName) != 2)
			{
				TestRunner->AddWarning(TEXT("The audio device started fewer generator sources than Play Source asked for; skipping."));
				return;
			}

			// A third stops the oldest and plays, so two still play. A stopped source no longer counts while its release
			// plays out.
			Host.GetExecutor()->ExecuteEvent("Fill", FSubsonicParameterStore());
			ASSERT_THAT(AreEqual(2, DataStore->ReleaseFinishedAndCountPlaying(ScopeKey, SourceName)));

			// A play at a Max Count of 1 stops both and plays. Limit would have stopped the older one and ignored the play,
			// leaving the newer one, and a play that stopped nothing would leave three.
			Host.GetExecutor()->ExecuteEvent("Steal", FSubsonicParameterStore());
			ASSERT_THAT(AreEqual(1, DataStore->ReleaseFinishedAndCountPlaying(ScopeKey, SourceName)));
		}

		TEST_METHOD(ALimitBelowThePlayingCountStopsTheOldestSourcesBeforeItIgnoresThePlay)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			// A play reaches a generator source only on an audio device, and a process run with -nosound has none.
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (!DeviceManager || !DeviceManager->GetMainAudioDeviceHandle().IsValid())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Source to play on; skipping."));
				return;
			}

			// The three plays that fill the name each take a mixer generator source, of a pool au.NumGeneratorSources sizes.
			const IConsoleVariable* GeneratorSources = IConsoleManager::Get().FindConsoleVariable(TEXT("au.NumGeneratorSources"));
			if (!GeneratorSources || GeneratorSources->GetInt() < 3)
			{
				TestRunner->AddWarning(TEXT("au.NumGeneratorSources leaves fewer than the 3 generator sources this test plays; skipping."));
				return;
			}

			// Three events play a wave once on one name under Limit: FillPing and FillNoise at a Max Count of 3, and PlayOne at 1.
			// The newest sound is the only one of its wave, so the name's addressable sound tells which sound plays on.
			USoundWave* Ping = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing"));
			USoundWave* Noise = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise"));
			ASSERT_THAT(IsTrue(Ping && Noise));
			const FName SourceName = "LimitSource";
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			const auto AddLimitPlay = [Collection, SourceName, &Definition](const FName EventName, USoundWave* Wave, const int32 MaxCount)
			{
				Definition.AddEvent(EventName);
				Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction({ .Collection = Collection->GetHandle(), .EventName = EventName });
				if (!ActionDefinition)
				{
					return false;
				}

				FActionStruct PlayAction = MakePlayAction(Wave);
				FSubsonicEventAction_GeneratorSourcePlay& Play = PlayAction.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>();
				Play.SetAudioHandleName(GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Handle), SourceName);
				Play.TriggerMode = ESubsonicTriggerMode::Limit;
				Play.MaxCount = MaxCount;
				ActionDefinition->SetAction(MoveTemp(PlayAction));
				return true;
			};
			ASSERT_THAT(IsTrue(AddLimitPlay("FillPing", Ping, 3)));
			ASSERT_THAT(IsTrue(AddLimitPlay("FillNoise", Noise, 3)));
			ASSERT_THAT(IsTrue(AddLimitPlay("PlayOne", Ping, 1)));
			Definition.SyncAudioHandles();

			FActorTestSpawner Spawner;
			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			const Core::FExecutorScopeKey ScopeKey(Host.GetExecutor()->GetExecutor());
			USubsonicGeneratorSourceDataStore* DataStore = FindDeviceSubsystem<USubsonicGeneratorSourceDataStore>(ScopeKey);
			ASSERT_THAT(IsNotNull(DataStore));
			CA_ASSUME(DataStore);

			// Three plays fill the name, the newest the noise. The pool holds them, so all three start.
			Host.GetExecutor()->ExecuteEvent("FillPing", FSubsonicParameterStore());
			Host.GetExecutor()->ExecuteEvent("FillPing", FSubsonicParameterStore());
			Host.GetExecutor()->ExecuteEvent("FillNoise", FSubsonicParameterStore());
			ASSERT_THAT(AreEqual(3, DataStore->ReleaseFinishedAndCountPlaying(ScopeKey, SourceName)));
			ASSERT_THAT(IsTrue(DataStore->FindPlayingSound(ScopeKey, SourceName) == Noise));

			// A play at a Max Count of 1 stops the two oldest, so no more sources play than it allows, and then, at its Max
			// Count, plays nothing itself: the noise plays on, still the name's addressable sound.
			TestRunner->AddExpectedMessagePlain(TEXT("which is its Max Count"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			Host.GetExecutor()->ExecuteEvent("PlayOne", FSubsonicParameterStore());
			ASSERT_THAT(AreEqual(1, DataStore->ReleaseFinishedAndCountPlaying(ScopeKey, SourceName)));
			ASSERT_THAT(IsTrue(DataStore->FindPlayingSound(ScopeKey, SourceName) == Noise));
		}

		TEST_METHOD(AnEditDropsTheBindingsOfEntriesPastTheEnd)
		{
			using namespace GeneratorSourceActionsTestPrivate;

			// A selector of three waves, with bindings on the last entry, the first and a shared value.
			FActionStruct Action = MakePlayAction(nullptr);
			FGeneratorSourcePlayContext& Context = Action.GetMutable<FSubsonicEventAction_GeneratorSourcePlay>().Context;
			Context.Sounds.SoundData = { MakeEntry(MakeWave()), MakeEntry(MakeWave()), MakeEntry(MakeWave()) };
			Context.SetSoundMode(MakeMode<FSoundContainerMode_Random>());
			const FName LastAttackPath = "Context.Sounds.SoundData[2].EntryData.AttackTime";
			const FName FirstVolumePath = "Context.Sounds.SoundData[0].EntryData.Volume";
			const FName SharedVolumePath = "Context.Sounds.ContainerData.Volume";
			Action.GetMutable().AddPropertyBinding("Last", LastAttackPath);
			Action.GetMutable().AddPropertyBinding("First", FirstVolumePath);
			Action.GetMutable().AddPropertyBinding("Shared", SharedVolumePath);

			// An interactive edit leaves them all; a committed one after Sound mode kept one entry drops the last's alone.
			Context.SetSoundMode(MakeMode<FSoundContainerMode_Sound>());
			ASSERT_THAT(IsFalse(Action.GetMutable().OnPostEditChange(Core::FActionHandle(), true /* bInIsInteractive */, nullptr)));
			ASSERT_THAT(IsTrue(Action.GetMutable().OnPostEditChange(Core::FActionHandle(), false /* bInIsInteractive */, nullptr)));
			ASSERT_THAT(IsTrue(Action.Get().GetBoundParameterForProperty(LastAttackPath).IsNone()));
			ASSERT_THAT(AreEqual(FName("First"), Action.Get().GetBoundParameterForProperty(FirstVolumePath)));
			ASSERT_THAT(AreEqual(FName("Shared"), Action.Get().GetBoundParameterForProperty(SharedVolumePath)));

			// Nothing left to drop, a further edit reports no change.
			ASSERT_THAT(IsFalse(Action.GetMutable().OnPostEditChange(Core::FActionHandle(), false /* bInIsInteractive */, nullptr)));
		}
#endif // WITH_EDITOR
	};
} // namespace UE::Subsonic::Test
