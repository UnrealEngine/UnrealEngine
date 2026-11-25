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
#include "StructUtils/PropertyBag.h"
#include "SubsonicActionEventViewCustomization.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SubsonicPlayModes.h"
#include "SubsonicSoundContainer.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "WaveformLaneData.h"

#include <initializer_list>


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

		// The action itself, for a test to set up what no card edit makes.
		FSubsonicEventAction_GeneratorSourcePlay* FindMutablePlay(USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle)
		{
			Core::FSubsonicEventActionDefinition* Definition = Collection.GetMutableDefinition().FindMutableAction(ActionHandle);
			return Definition ? static_cast<FSubsonicEventAction_GeneratorSourcePlay*>(Definition->GetMutableActionBase()) : nullptr;
		}

		// One entry per wave, in order, with no values of its own; a null wave leaves its entry empty.
		void SetEntries(FSoundContainer& Sounds, std::initializer_list<USoundWave*> Waves)
		{
			Sounds.SoundData.Reset();
			for (USoundWave* Wave : Waves)
			{
				Sounds.SoundData.AddDefaulted_GetRef().SoundWave = Wave;
			}
		}

		const USoundWave* GetEntrySound(const FSubsonicEventAction_GeneratorSourcePlay& Play, int32 Index)
		{
			const TArray<FSoundContainerEntry>& Entries = Play.Context.Sounds.SoundData;
			return Entries.IsValidIndex(Index) ? Entries[Index].SoundWave.Get() : nullptr;
		}

		// Whether the entry at Index exists and names no sound, by its path, so a sound not loaded still counts as named.
		bool IsEntryEmpty(const FSubsonicEventAction_GeneratorSourcePlay& Play, int32 Index)
		{
			const TArray<FSoundContainerEntry>& Entries = Play.Context.Sounds.SoundData;
			return Entries.IsValidIndex(Index) && Entries[Index].SoundWave.IsNull();
		}

		PlayActionCardModel::FKnobTarget MakeTarget(PlayActionCardModel::EKnob Knob, int32 EntryIndex)
		{
			return PlayActionCardModel::FKnobTarget{ .Knob = Knob, .EntryIndex = EntryIndex };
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

		TEST_METHOD(CardShowsForASelectorOrAnUnsetOrPlainSound)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			ASSERT_THAT(IsTrue(HasCard(*Play)));
			SetEntries(Play->Context.Sounds, { MakeWave() });
			ASSERT_THAT(IsTrue(HasCard(*Play)));
			SetEntries(Play->Context.Sounds, { NewObject<UMetaSoundSource>(GetTransientPackage()) });
			ASSERT_THAT(IsFalse(HasCard(*Play)));
			SetEntries(Play->Context.Sounds, { NewObject<USoundWaveProcedural>(GetTransientPackage()) });
			ASSERT_THAT(IsFalse(HasCard(*Play)));

			// A selector has a card whatever its entries hold.
			Play->Context.Sounds.Mode.InitializeAs<FSoundContainerMode_Random>();
			ASSERT_THAT(IsTrue(HasCard(*Play)));
		}

		TEST_METHOD(SelectorRuleTypesListEveryConcreteRuleByName)
		{
			using namespace PlayActionCardModel;

			// The abstract selector base is left out, and the rules sort by display name.
			const TArray<const UScriptStruct*> RuleTypes = GetSelectorRuleTypes();
			const int32 RandomIndex = RuleTypes.IndexOfByKey(FSoundContainerMode_Random::StaticStruct());
			const int32 ShuffleIndex = RuleTypes.IndexOfByKey(FSoundContainerMode_Shuffle::StaticStruct());
			ASSERT_THAT(IsTrue(RandomIndex != INDEX_NONE && ShuffleIndex != INDEX_NONE));
			ASSERT_THAT(IsTrue(RandomIndex < ShuffleIndex));
			ASSERT_THAT(IsFalse(RuleTypes.Contains(FSoundContainerMode_Selector::StaticStruct())));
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

		TEST_METHOD(PlayableSoundAssetsAreWavesAndMetaSounds)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsTrue(IsPlayableSoundAsset(MakeAssetData(*USoundWave::StaticClass()))));
			ASSERT_THAT(IsTrue(IsPlayableSoundAsset(MakeAssetData(*UMetaSoundSource::StaticClass()))));
			ASSERT_THAT(IsFalse(IsPlayableSoundAsset(MakeAssetData(*USoundWaveProcedural::StaticClass()))));
			ASSERT_THAT(IsFalse(IsPlayableSoundAsset(FAssetData())));
		}

		TEST_METHOD(SoundDropFollowsTheMode)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			USoundWave* HeldWave = MakeWave();
			const FAssetData Wave(HeldWave);
			const FAssetData OtherWave(MakeWave());
			const FAssetData MetaSound = MakeAssetData(*UMetaSoundSource::StaticClass());
			const FAssetData ProceduralWave = MakeAssetData(*USoundWaveProcedural::StaticClass());

			// In Sound mode one sound replaces the sound, and several waves make a selector.
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { Wave }, false) == ESoundDrop::SetSound));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { MetaSound }, false) == ESoundDrop::SetSound));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { ProceduralWave }, false) == ESoundDrop::None));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { Wave, OtherWave }, false) == ESoundDrop::AddWaves));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { MetaSound, ProceduralWave }, false) == ESoundDrop::None));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { Wave }, true) == ESoundDrop::None));

			// A binding on the sound refuses a replacement, and several waves, which would make a selector that hides it.
			Play->AddPropertyBinding(BoundParameterName, GetSoundPropertyPath());
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { Wave }, false) == ESoundDrop::None));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { Wave, OtherWave }, false) == ESoundDrop::None));

			// In Selector mode only the waves the entries lack are added, once each, whatever the first entry's binding.
			Play->Context.Sounds.Mode.InitializeAs<FSoundContainerMode_Random>();
			SetEntries(Play->Context.Sounds, { HeldWave });
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { Wave }, false) == ESoundDrop::None));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { MetaSound }, false) == ESoundDrop::None));
			ASSERT_THAT(IsTrue(ResolveSoundDrop(*Play, { Wave, OtherWave }, false) == ESoundDrop::AddWaves));
			ASSERT_THAT(AreEqual(1, FindWavesToAdd(*Play, { Wave, OtherWave, OtherWave }).Num()));
		}

		TEST_METHOD(ModeChangeKeepsTheEntriesTheModePlaysAndTheirValues)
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

			// The Sound mode wave is the selector's first, with the values it played with, and only the first comes back.
			USoundWave* Wave = MakeWave();
			USoundWave* const Waves[] = { Wave, MakeWave() };
			const FKnobTarget FirstAttack = MakeTarget(EKnob::Attack, 0);
			SSubsonicPlayActionCard::SetSound(Context, Wave);
			SSubsonicPlayActionCard::SetKnobValue(Context, FirstAttack, GetKnobSpec(EKnob::Attack, WaveSeconds), 0.5f);
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(2, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(GetEntrySound(*Play, 0) == Wave));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, FirstAttack) == 0.5f));

			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Sound::StaticStruct());
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(1, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(Play->Context.GetSound() == Wave));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, FirstAttack) == 0.5f));

			// A MetaSound is cleared on the way into Selector mode, so the action holds no reference to it. Set here
			// directly: setting one through the card initializes it, and an empty transient MetaSound fails to register.
			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			SetEntries(MutablePlay->Context.Sounds, { NewObject<UMetaSoundSource>(GetTransientPackage()) });
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Random::StaticStruct());
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.Sounds.SoundData.IsEmpty()));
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

			// The path the Details binding extension writes for the wave of the container's first entry.
			ASSERT_THAT(IsTrue(GetSoundPropertyPath() == FName("Context.Sounds.SoundData[0].SoundWave")));

			Play->AddPropertyBinding(BoundParameterName, GetSoundPropertyPath());
			ASSERT_THAT(IsTrue(IsSoundBound(*Play)));
			ASSERT_THAT(IsFalse(CanAcceptWave(*Play, false)));
			Play->RemovePropertyBinding(GetSoundPropertyPath());
			ASSERT_THAT(IsFalse(IsSoundBound(*Play)));

			Play->AddPropertyBinding(BoundParameterName, GetKnobPropertyPath(MakeTarget(EKnob::Volume, INDEX_NONE)));
			ASSERT_THAT(IsFalse(IsSoundBound(*Play)));
			ASSERT_THAT(IsTrue(CanAcceptWave(*Play, false)));
		}

		TEST_METHOD(SetSoundWritesOneUndoableEdit)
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

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			USoundWave* Wave = MakeWave();
			SSubsonicPlayActionCard::SetSound(Context, Wave);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			// Neither the Sound already held nor a class Play Source does not play opens a transaction.
			SSubsonicPlayActionCard::SetSound(Context, Wave);
			SSubsonicPlayActionCard::SetSound(Context, NewObject<USoundWaveProcedural>(GetTransientPackage()));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.GetSound() == Wave));

			// Picking a Sound from Selector mode switches back, even to the Sound the first entry already holds. A MetaSound
			// is left out here: setting one initializes it, and an empty transient one fails to register, logging an error.
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Random::StaticStruct());
			SSubsonicPlayActionCard::SetSound(Context, Wave);
			ASSERT_THAT(AreEqual(TransactionCount + 3, TransactionBuffer.GetUndoableTransactionCount()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Sound>()));
			ASSERT_THAT(IsTrue(Play->Context.GetSound() == Wave));

			for (int32 Undo = 0; Undo < 3; ++Undo)
			{
				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			}
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(1, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(IsEntryEmpty(*Play, 0)));

			// A new Sound replaces the entry's wave and keeps the values it plays with.
			const FKnobTarget FirstStop = MakeTarget(EKnob::Stop, 0);
			SSubsonicPlayActionCard::SetSound(Context, Wave);
			SSubsonicPlayActionCard::SetKnobValue(Context, FirstStop, GetKnobSpec(EKnob::Stop, WaveSeconds), 1.5f);
			USoundWave* OtherWave = MakeWave();
			SSubsonicPlayActionCard::SetSound(Context, OtherWave);
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.GetSound() == OtherWave));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, FirstStop) == 1.5f));
		}

		TEST_METHOD(TheLoopToggleWritesThePlaybackModeInOneUndoableEdit)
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

			// A new Play Source plays its wave once, and has no lane for the toggle until it has a wave.
			TOptional<FCardAction> Action = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Action.IsSet()));
			ASSERT_THAT(IsTrue(GetPlaybackMode(*Action) == ESubsonicPlaybackMode::OneShot));
			ASSERT_THAT(IsFalse(HasLane(*Action)));

			// The toggle writes Loop in one undoable edit; the mode the action already has writes nothing, nor does a
			// read-only context.
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			SSubsonicPlayActionCard::SetPlaybackMode(Context, ESubsonicPlaybackMode::Loop);
			SSubsonicPlayActionCard::SetPlaybackMode(Context, ESubsonicPlaybackMode::Loop);
			FActionEventViewContext ReadOnlyContext = Context;
			ReadOnlyContext.bIsReadOnly = true;
			SSubsonicPlayActionCard::SetPlaybackMode(ReadOnlyContext, ESubsonicPlaybackMode::OneShot);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->PlaybackMode == ESubsonicPlaybackMode::Loop));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->PlaybackMode == ESubsonicPlaybackMode::OneShot));

			// A wave gives the card its lane.
			SSubsonicPlayActionCard::SetSound(Context, MakeWave());
			Action = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Action.IsSet()));
			ASSERT_THAT(IsTrue(HasLane(*Action)));

			// A MetaSound plays as its graph does, so the action hides its playback mode and the card has no lane for a toggle.
			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			CA_ASSUME(MutablePlay);
			SetEntries(MutablePlay->Context.Sounds, { NewObject<UMetaSoundSource>(GetTransientPackage()) });
			Action = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Action.IsSet()));
			ASSERT_THAT(IsFalse(GetPlaybackMode(*Action).IsSet()));
			ASSERT_THAT(IsFalse(HasLane(*Action)));
			SSubsonicPlayActionCard::SetPlaybackMode(Context, ESubsonicPlaybackMode::Loop);
			ASSERT_THAT(IsTrue(MutablePlay->PlaybackMode == ESubsonicPlaybackMode::OneShot));

			// Play Sound's lanes toggle its playback mode too, found through its registration, as its type is private to
			// SubsonicEngine.
			const UScriptStruct* PlaySoundStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/SubsonicEngine.SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlaySoundStruct));
			CA_ASSUME(PlaySoundStruct);
			TInstancedStruct<Core::FSubsonicEventActionBase> PlaySound;
			PlaySound.InitializeAsScriptStruct(PlaySoundStruct);
			const TOptional<FCardAction> NewSound = FindCardAction(PlaySound.Get(), *PlaySoundStruct);
			ASSERT_THAT(IsTrue(NewSound.IsSet()));
			ASSERT_THAT(IsTrue(GetPlaybackMode(*NewSound) == ESubsonicPlaybackMode::OneShot));
			ASSERT_THAT(IsTrue(WritePlaybackMode(PlaySound.GetMutable(), *PlaySoundStruct, ESubsonicPlaybackMode::Loop)));
			const TOptional<FCardAction> LoopingSound = FindCardAction(PlaySound.Get(), *PlaySoundStruct);
			ASSERT_THAT(IsTrue(LoopingSound.IsSet()));
			ASSERT_THAT(IsTrue(GetPlaybackMode(*LoopingSound) == ESubsonicPlaybackMode::Loop));
		}

		TEST_METHOD(ANewSoundScalesTheTimeValuesByItsLength)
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

			USoundWave* LongWave = MakeWave();
			LongWave->Duration = 1.0f;
			USoundWave* ShortWave = MakeWave();
			ShortWave->Duration = 0.5f;
			SSubsonicPlayActionCard::SetSound(Context, LongWave);
			const FKnobTarget Attack = MakeTarget(EKnob::Attack, 0);
			const FKnobTarget Start = MakeTarget(EKnob::Start, 0);
			const FKnobTarget Stop = MakeTarget(EKnob::Stop, 0);
			SSubsonicPlayActionCard::SetKnobValue(Context, Attack, GetKnobSpec(EKnob::Attack, LongWave->Duration), 0.5f);
			SSubsonicPlayActionCard::SetKnobValue(Context, Start, GetKnobSpec(EKnob::Start, LongWave->Duration), 0.2f);
			SSubsonicPlayActionCard::SetKnobValue(Context, Stop, GetKnobSpec(EKnob::Stop, LongWave->Duration), 0.8f);
			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			CA_ASSUME(MutablePlay);
			ASSERT_THAT(IsNear(0.5f, ReadKnobValue(MutablePlay->Context.Sounds, Attack), UE_KINDA_SMALL_NUMBER));
			MutablePlay->AddPropertyBinding(BoundParameterName, GetKnobPropertyPath(Stop));

			// A wave half as long halves the fade in and the window start, so each keeps its place in the wave; the bound
			// window end keeps its own.
			SSubsonicPlayActionCard::SetSound(Context, ShortWave);
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.GetSound() == ShortWave));
			ASSERT_THAT(IsNear(0.25f, ReadKnobValue(Play->Context.Sounds, Attack), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(0.1f, ReadKnobValue(Play->Context.Sounds, Start), UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(0.8f, ReadKnobValue(Play->Context.Sounds, Stop), UE_KINDA_SMALL_NUMBER));

			// A wave of no known length leaves the values as they are.
			SSubsonicPlayActionCard::SetSound(Context, MakeWave());
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsNear(0.25f, ReadKnobValue(Play->Context.Sounds, Attack), UE_KINDA_SMALL_NUMBER));
		}

		TEST_METHOD(ADropOnASelectorRowReplacesItsWave)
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

			USoundWave* First = MakeWave();
			First->Duration = 1.0f;
			USoundWave* Second = MakeWave();
			USoundWave* Replacement = MakeWave();
			Replacement->Duration = 0.5f;
			USoundWave* const Waves[] = { First, Second };
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			const FKnobTarget FirstAttack = MakeTarget(EKnob::Attack, 0);
			SSubsonicPlayActionCard::SetKnobValue(Context, FirstAttack, GetKnobSpec(EKnob::Attack, First->Duration), 0.5f);

			// A row takes the first wave asset dropped on it, by its class alone; nothing on a read-only row, past the entries,
			// or for assets that hold no plain wave.
			const TArray<FAssetData> Assets = { MakeAssetData(*UMetaSoundSource::StaticClass()), MakeAssetData(*USoundWave::StaticClass()) };
			const TArray<FAssetData> NoWaves = { MakeAssetData(*UMetaSoundSource::StaticClass()) };
			TOptional<FCardAction> Action = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Action.IsSet()));
			ASSERT_THAT(IsTrue(FindReplacementWave(*Action, 0, Assets, false) == &Assets[1]));
			ASSERT_THAT(IsNull(FindReplacementWave(*Action, 0, Assets, true)));
			ASSERT_THAT(IsNull(FindReplacementWave(*Action, 2, Assets, false)));
			ASSERT_THAT(IsNull(FindReplacementWave(*Action, 0, NoWaves, false)));

			// The replacement takes the entry's place in one undoable edit, keeping the others, with the entry's fade in scaled
			// to the new wave's length.
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			SSubsonicPlayActionCard::ReplaceWave(Context, 0, Replacement);
			SSubsonicPlayActionCard::ReplaceWave(Context, 0, Replacement);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(2, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(GetEntrySound(*Play, 0) == Replacement));
			ASSERT_THAT(IsTrue(GetEntrySound(*Play, 1) == Second));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.25f, ReadKnobValue(Play->Context.Sounds, FirstAttack))));

			// A row whose wave a binding drives takes none.
			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			CA_ASSUME(MutablePlay);
			MutablePlay->AddPropertyBinding(BoundParameterName, SoundContainer::MakeWavePropertyPath("Context.Sounds", 1));
			Action = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Action.IsSet()));
			ASSERT_THAT(IsNull(FindReplacementWave(*Action, 1, Assets, false)));
			SSubsonicPlayActionCard::ReplaceWave(Context, 1, Replacement);
			ASSERT_THAT(IsTrue(GetEntrySound(*MutablePlay, 1) == Second));
		}

		TEST_METHOD(SoundModeAndSelectionWriteOnlyChanges)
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
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Sound::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));

			// Choosing a rule enters Selector mode; choosing it again writes nothing.
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Random::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Random::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Random>()));

			// A second rule is an edit of its own.
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Shuffle::StaticStruct());
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Shuffle>()));
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));

			// Adding waves keeps the selector, and so its rule.
			USoundWave* const Waves[] = { MakeWave() };
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Shuffle>()));
			ASSERT_THAT(AreEqual(TransactionCount + 3, TransactionBuffer.GetUndoableTransactionCount()));

			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Sound::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount + 4, TransactionBuffer.GetUndoableTransactionCount()));
		}

		TEST_METHOD(RuleSwitchRebuildsTheCardOnlyWhenItEmptiesEntries)
		{
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithPlayAction(ActionHandle);
			FActionEventViewContext Context;
			Context.ActionHandle = ActionHandle;
			Context.Collection = Collection;

			TOptional<EActionEventViewMutation> LastMutation;
			Context.OnMutated = FOnActionEventViewMutated::CreateLambda([&LastMutation](const Core::FActionHandle&, EActionEventViewMutation Mutation)
			{
				LastMutation = Mutation;
			});

			// Entering Selector mode rebuilds the card; one rule for another does not.
			USoundWave* const Waves[] = { MakeWave() };
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Shuffle::StaticStruct());
			ASSERT_THAT(IsTrue(LastMutation.IsSet() && *LastMutation == EActionEventViewMutation::Value));

			// A subclass the Details array let in is emptied in place by the switch, so its row changes and the card
			// rebuilds. The entry stays, so the waves after it keep the indices their bindings name.
			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			MutablePlay->Context.Sounds.SoundData.AddDefaulted_GetRef().SoundWave = NewObject<USoundWaveProcedural>(GetTransientPackage());
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Random::StaticStruct());
			ASSERT_THAT(IsTrue(LastMutation.IsSet() && *LastMutation == EActionEventViewMutation::Structural));

			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(2, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsNotNull(GetEntrySound(*Play, 0)));
			ASSERT_THAT(IsTrue(Play->Context.Sounds.SoundData[1].SoundWave.IsNull()));
		}

		TEST_METHOD(AddWavesAndRemoveWaveWriteOneUndoableEditEach)
		{
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithPlayAction(ActionHandle);
			FActionEventViewContext Context;
			Context.ActionHandle = ActionHandle;
			Context.Collection = Collection;

			USoundWave* FirstWave = MakeWave();
			USoundWave* SecondWave = MakeWave();
			USoundWave* const Waves[] = { FirstWave, SecondWave, FirstWave, NewObject<USoundWaveProcedural>(GetTransientPackage()) };

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			// Sound mode becomes a Random selector. The repeat and the subclass are left out, each wave added holds the values
			// Play Source reads, and adding only waves already held writes nothing.
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Random>()));
			ASSERT_THAT(AreEqual(2, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsNotNull(Play->Context.Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0)));
			ASSERT_THAT(IsNotNull(Play->Context.Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(1)));
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			SSubsonicPlayActionCard::RemoveWave(Context, 0);
			SSubsonicPlayActionCard::RemoveWave(Context, 5);
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(1, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(GetEntrySound(*Play, 0) == SecondWave));

			// Undoing the add returns the action to Sound mode with its one entry, empty.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Sound>()));
			ASSERT_THAT(AreEqual(1, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(IsEntryEmpty(*Play, 0)));
		}

		TEST_METHOD(RemoveWaveMovesLaterBindingsWithTheirWaves)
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

			USoundWave* const Waves[] = { MakeWave(), MakeWave(), MakeWave() };
			SSubsonicPlayActionCard::AddWaves(Context, Waves);

			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			const FName RemovedParameterName = "RemovedParameter";
			const FName RemovedLevelName = "RemovedLevel";
			const FName AttackParameterName = "AttackParameter";
			const FName SharedParameterName = "SharedParameter";
			MutablePlay->AddPropertyBinding(RemovedParameterName, FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(0));
			MutablePlay->AddPropertyBinding(RemovedLevelName, GetKnobPropertyPath(MakeTarget(EKnob::Volume, 0)));
			MutablePlay->AddPropertyBinding(BoundParameterName, FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(2));
			MutablePlay->AddPropertyBinding(AttackParameterName, GetKnobPropertyPath(MakeTarget(EKnob::Attack, 2)));
			MutablePlay->AddPropertyBinding(SharedParameterName, GetKnobPropertyPath(MakeTarget(EKnob::Volume, INDEX_NONE)));

			// The removed entry's bindings, on its wave and its values, go with it; the last wave's move down with it, and a
			// shared value's stays.
			SSubsonicPlayActionCard::RemoveWave(Context, 0);
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(2, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(GetEntrySound(*Play, 1) == Waves[2]));
			ASSERT_THAT(IsTrue(Play->GetBoundParameterForProperty(FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(0)).IsNone()));
			ASSERT_THAT(IsTrue(Play->GetBoundParameterForProperty(FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(1)) == BoundParameterName));
			ASSERT_THAT(IsTrue(Play->GetBoundParameterForProperty(FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(2)).IsNone()));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, MakeTarget(EKnob::Volume, 0))));
			ASSERT_THAT(IsTrue(Play->GetBoundParameterForProperty(GetKnobPropertyPath(MakeTarget(EKnob::Attack, 1))) == AttackParameterName));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, MakeTarget(EKnob::Attack, 2))));
			ASSERT_THAT(IsTrue(Play->GetBoundParameterForProperty(GetKnobPropertyPath(MakeTarget(EKnob::Volume, INDEX_NONE))) == SharedParameterName));
		}

		TEST_METHOD(BoundSoundRefusesSelectorWrites)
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

			USoundWave* Wave = MakeWave();
			SSubsonicPlayActionCard::SetSound(Context, Wave);

			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			MutablePlay->AddPropertyBinding(BoundParameterName, GetSoundPropertyPath());

			// Neither adding waves nor choosing a rule makes a selector of a bound Sound, which would hide the binding.
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			USoundWave* const Waves[] = { MakeWave(), MakeWave() };
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Random::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));

			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Sound>()));
			ASSERT_THAT(IsTrue(Play->Context.GetSound() == Wave));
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

			// Linear in amplitude across 0 .. 2 gain, which puts unity mid-arc.
			const FKnobSpec Volume = GetKnobSpec(EKnob::Volume, WaveSeconds);
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, KnobValueToArcPosition(Volume, 0.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(Volume.MinValue, ArcPositionToKnobValue(Volume, 0.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(Volume.MaxValue, ArcPositionToKnobValue(Volume, 1.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(-6.0f, ArcPositionToKnobValue(Volume, KnobValueToArcPosition(Volume, -6.0f)), 0.01f)));

			// An entry's own level reads the same, and says it stacks on the shared one.
			const FKnobSpec StackedVolume = GetKnobSpec(EKnob::Volume, WaveSeconds, true);
			ASSERT_THAT(IsTrue(StackedVolume.MinValue == Volume.MinValue && StackedVolume.MaxValue == Volume.MaxValue));
			ASSERT_THAT(IsFalse(StackedVolume.Tooltip.EqualTo(Volume.Tooltip)));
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

		TEST_METHOD(KnobEditedStateFollowsTheMetadataDefaults)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			// Without metadata every knob reads its default.
			FSoundContainer Sounds;
			for (const EKnob Knob : { EKnob::Volume, EKnob::Pitch, EKnob::LowPass, EKnob::HighPass })
			{
				ASSERT_THAT(IsFalse(IsKnobEdited(Sounds, MakeTarget(Knob, INDEX_NONE))));
			}
			for (const EKnob Knob : { EKnob::Volume, EKnob::Pitch, EKnob::LowPass, EKnob::HighPass, EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
			{
				ASSERT_THAT(IsFalse(IsKnobEdited(Sounds, MakeTarget(Knob, 0))));
			}

			// A shared value gives the container its metadata.
			const FKnobTarget SharedVolume = MakeTarget(EKnob::Volume, INDEX_NONE);
			WriteKnobValue(Sounds, SharedVolume, -6.0f);
			const FSoundContainerPlaybackMetadata* Shared = Sounds.ContainerMetadata.GetPtr<FSoundContainerPlaybackMetadata>();
			ASSERT_THAT(IsNotNull(Shared));
			ASSERT_THAT(IsTrue(Shared->Volume == -6.0f));
			ASSERT_THAT(IsTrue(IsKnobEdited(Sounds, SharedVolume)));
			WriteKnobValue(Sounds, SharedVolume, GetKnobDefaultValue(EKnob::Volume));
			ASSERT_THAT(IsFalse(IsKnobEdited(Sounds, SharedVolume)));

			// Only Volume and Pitch may go below zero, as the fields' ClampMin metadata says. Sound mode's first value of
			// its entry makes the entry.
			WriteKnobValue(Sounds, MakeTarget(EKnob::Pitch, INDEX_NONE), -12.0f);
			ASSERT_THAT(IsTrue(Sounds.ContainerMetadata.Get<FSoundContainerPlaybackMetadata>().PitchShift == -12.0f));
			WriteKnobValue(Sounds, MakeTarget(EKnob::Attack, 0), -1.0f);
			const FSoundContainerEntryPlaybackMetadata* Entry = Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0);
			ASSERT_THAT(IsNotNull(Entry));
			ASSERT_THAT(IsTrue(Entry->AttackTime == 0.0f));

			// Each envelope and window knob writes its own field, and the entry's level its own, apart from the shared one.
			WriteKnobValue(Sounds, MakeTarget(EKnob::Decay, 0), 0.75f);
			WriteKnobValue(Sounds, MakeTarget(EKnob::Release, 0), 1.5f);
			WriteKnobValue(Sounds, MakeTarget(EKnob::Start, 0), 0.25f);
			WriteKnobValue(Sounds, MakeTarget(EKnob::Stop, 0), 1.25f);
			WriteKnobValue(Sounds, MakeTarget(EKnob::Volume, 0), -3.0f);
			Entry = Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0);
			ASSERT_THAT(IsNotNull(Entry));
			ASSERT_THAT(IsTrue(Entry->DecayTime == 0.75f));
			ASSERT_THAT(IsTrue(Entry->ReleaseTime == 1.5f));
			ASSERT_THAT(IsTrue(Entry->StartTime == 0.25f));
			ASSERT_THAT(IsTrue(Entry->StopTime == 1.25f));
			ASSERT_THAT(IsTrue(Entry->Volume == -3.0f));
			ASSERT_THAT(IsFalse(IsKnobEdited(Sounds, MakeTarget(EKnob::Attack, 0))));
			ASSERT_THAT(IsFalse(IsKnobEdited(Sounds, SharedVolume)));

			// A time knob without an entry, and an entry past the others, write nothing.
			WriteKnobValue(Sounds, MakeTarget(EKnob::Attack, INDEX_NONE), 1.0f);
			WriteKnobValue(Sounds, MakeTarget(EKnob::Attack, 3), 1.0f);
			ASSERT_THAT(AreEqual(1, Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(ReadKnobValue(Sounds, MakeTarget(EKnob::Attack, INDEX_NONE)) == GetKnobDefaultValue(EKnob::Attack)));
		}

		TEST_METHOD(TimeKnobsStopAtTheirWave)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			// Without a plain wave to measure, the time knobs keep a ten second range.
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(*Play, INDEX_NONE) == 10.0f));
			SetEntries(Play->Context.Sounds, { NewObject<USoundWaveProcedural>(GetTransientPackage()) });
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(*Play, 0) == 10.0f));

			USoundWave* Wave = MakeWave();
			Wave->Duration = 2.5f;
			SetEntries(Play->Context.Sounds, { Wave });
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(*Play, 0) == 2.5f));

			for (const EKnob Knob : { EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
			{
				const FKnobSpec Spec = GetKnobSpec(Knob, GetKnobTimeLimit(*Play, 0));
				ASSERT_THAT(IsTrue(Spec.MaxValue == 2.5f));
				ASSERT_THAT(IsTrue(ClampKnobValue(Spec, 5.0f) == 2.5f));
			}

			// Each of a selector's waves stops its knobs at its own length, an empty entry keeps the ten seconds, and the
			// longest wave bounds the selector as a whole.
			USoundWave* LongWave = MakeWave();
			LongWave->Duration = 4.0f;
			Play->Context.Sounds.Mode.InitializeAs<FSoundContainerMode_Random>();
			SetEntries(Play->Context.Sounds, { Wave, nullptr, LongWave });
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(*Play, 0) == 2.5f));
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(*Play, 1) == 10.0f));
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(*Play, 2) == 4.0f));
			ASSERT_THAT(IsTrue(GetKnobTimeLimit(*Play, INDEX_NONE) == 4.0f));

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

			FSoundContainerEntryPlaybackMetadata Entry;
			Entry.StartTime = 0.5f;
			Entry.StopTime = 1.5f;
			const FKnobSpec Start = GetKnobSpec(EKnob::Start, WaveSeconds);
			const FKnobSpec Stop = GetKnobSpec(EKnob::Stop, WaveSeconds);

			// Start stays short of Stop, and Stop past Start, by the lane's minimum window.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.5f - WaveformLaneMinWindowSeconds, ClampKnobToWindow(Start, Entry, 1.8f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f + WaveformLaneMinWindowSeconds, ClampKnobToWindow(Stop, Entry, 0.2f))));
			ASSERT_THAT(IsTrue(ClampKnobToWindow(Start, Entry, 1.0f) == 1.0f));

			// Stop's "end" passes through, and while Stop plays to the end, Start stays short of the wave's end.
			ASSERT_THAT(IsTrue(ClampKnobToWindow(Stop, Entry, 0.0f) == 0.0f));
			Entry.StopTime = 0.0f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(WaveSeconds - WaveformLaneMinWindowSeconds, ClampKnobToWindow(Start, Entry, WaveSeconds))));

			// With Start at the time limit there is no room for a window, so a set Stop plays to the end.
			Entry.StartTime = WaveSeconds;
			ASSERT_THAT(IsTrue(ClampKnobToWindow(Stop, Entry, 1.0f) == 0.0f));

			// Other knobs pass through.
			ASSERT_THAT(IsTrue(ClampKnobToWindow(GetKnobSpec(EKnob::Volume, WaveSeconds), Entry, -12.0f) == -12.0f));
		}

		TEST_METHOD(KnobsKeepTheFadesWithinTheWave)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			FSoundContainerEntryPlaybackMetadata Entry;
			Entry.StartTime = 0.5f;
			Entry.StopTime = 1.5f;
			Entry.DecayTime = 0.25f;
			const FKnobSpec Attack = GetKnobSpec(EKnob::Attack, WaveSeconds);
			const FKnobSpec Decay = GetKnobSpec(EKnob::Decay, WaveSeconds);
			const FKnobSpec Start = GetKnobSpec(EKnob::Start, WaveSeconds);
			const FKnobSpec Stop = GetKnobSpec(EKnob::Stop, WaveSeconds);

			// Each fade takes no more of the 1 s window than the other leaves it.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.75f, ClampKnobToWindow(Attack, Entry, 2.0f))));
			Entry.AttackTime = 0.5f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.5f, ClampKnobToWindow(Decay, Entry, 2.0f))));
			ASSERT_THAT(IsTrue(ClampKnobToWindow(Decay, Entry, 0.4f) == 0.4f));

			// The window keeps room for both fades: Start stays short of Stop by them, and Stop past Start.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.75f, ClampKnobToWindow(Start, Entry, 1.4f))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(1.25f, ClampKnobToWindow(Stop, Entry, 0.8f))));

			// While Stop plays to the end, the wave's end bounds them.
			Entry.StopTime = 0.0f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(WaveSeconds - 0.5f - 0.25f, ClampKnobToWindow(Attack, Entry, WaveSeconds))));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(WaveSeconds - 0.75f, ClampKnobToWindow(Start, Entry, WaveSeconds))));
		}

		TEST_METHOD(ABoundOrLeftOutTimeHoldsNoEditBack)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			CA_ASSUME(Play);
			WriteKnobValue(Play->Context.Sounds, MakeTarget(EKnob::Start, 0), 0.25f);
			WriteKnobValue(Play->Context.Sounds, MakeTarget(EKnob::Decay, 0), 0.5f);
			ASSERT_THAT(IsTrue(GetEditableEntryTimes(FCardAction(*Play), 0).DecayTime == 0.5f));

			// A loop never reaches its fade out, so the fade out holds nothing back while it loops.
			Play->PlaybackMode = ESubsonicPlaybackMode::Loop;
			ASSERT_THAT(IsTrue(GetEditableEntryTimes(FCardAction(*Play), 0).DecayTime == 0.0f));
			Play->PlaybackMode = ESubsonicPlaybackMode::OneShot;

			// A bound fade out counts as none too, as its parameter decides it; the start, unbound, still counts.
			Play->AddPropertyBinding(BoundParameterName, GetKnobPropertyPath(MakeTarget(EKnob::Decay, 0)));
			const FSoundContainerEntryPlaybackMetadata Times = GetEditableEntryTimes(FCardAction(*Play), 0);
			ASSERT_THAT(IsTrue(Times.DecayTime == 0.0f));
			ASSERT_THAT(IsTrue(Times.StartTime == 0.25f));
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

			// The paths the Details binding extension writes for a field inside the container's instanced metadata, and any
			// container's own.
			const FKnobTarget SharedVolume = MakeTarget(EKnob::Volume, INDEX_NONE);
			ASSERT_THAT(IsTrue(GetKnobPropertyPath(SharedVolume) == FName("Context.Sounds.ContainerMetadata.Volume")));
			ASSERT_THAT(IsTrue(GetKnobPropertyPath(MakeTarget(EKnob::Attack, 2)) == FName("Context.Sounds.SoundData[2].Metadata.AttackTime")));
			ASSERT_THAT(IsTrue(GetKnobPropertyPath("Shell.Sounds", MakeTarget(EKnob::Pitch, 0)) == FName("Shell.Sounds.SoundData[0].Metadata.PitchShift")));

			Play->AddPropertyBinding(BoundParameterName, GetKnobPropertyPath(SharedVolume));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, SharedVolume)));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, MakeTarget(EKnob::Volume, 0))));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, MakeTarget(EKnob::LowPass, INDEX_NONE))));
			ASSERT_THAT(IsFalse(IsSoundBound(*Play)));

			// The property a binding drives is the shared field or the entry's; a time value has no shared field.
			const FProperty* SharedProperty = GetKnobProperty(SharedVolume);
			const FProperty* EntryProperty = GetKnobProperty(MakeTarget(EKnob::Attack, 0));
			ASSERT_THAT(IsNotNull(SharedProperty));
			ASSERT_THAT(IsNotNull(EntryProperty));
			ASSERT_THAT(IsTrue(SharedProperty->GetOwnerStruct() == FSoundContainerPlaybackMetadata::StaticStruct()));
			ASSERT_THAT(IsTrue(EntryProperty->GetOwnerStruct() == FSoundContainerEntryPlaybackMetadata::StaticStruct()));
			ASSERT_THAT(IsNull(GetKnobProperty(MakeTarget(EKnob::Attack, INDEX_NONE))));
		}

		TEST_METHOD(ABindingOnWhatHoldsAValueDrivesIt)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			// A binding on an entry drives every value inside it, so its knobs are bound; another entry's are not.
			const FName EntryPath = FSubsonicEventAction_GeneratorSourcePlay::MakeSoundEntryPropertyPath(0);
			Play->AddPropertyBinding(BoundParameterName, EntryPath);
			FName BoundPath;
			ASSERT_THAT(AreEqual(BoundParameterName, FindBoundParameter(*Play, GetKnobPropertyPath(MakeTarget(EKnob::Attack, 0)), &BoundPath)));
			ASSERT_THAT(AreEqual(EntryPath, BoundPath));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, MakeTarget(EKnob::Attack, 0))));
			ASSERT_THAT(IsTrue(IsSoundBound(*Play)));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, MakeTarget(EKnob::Attack, 1))));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, MakeTarget(EKnob::Volume, INDEX_NONE))));

			// A binding on the value itself is the one named.
			const FName AttackPath = GetKnobPropertyPath(MakeTarget(EKnob::Attack, 0));
			Play->AddPropertyBinding("OwnParameter", AttackPath);
			ASSERT_THAT(AreEqual(FName("OwnParameter"), FindBoundParameter(*Play, AttackPath, &BoundPath)));
			ASSERT_THAT(AreEqual(AttackPath, BoundPath));
		}

		TEST_METHOD(BankAndLaneKnobsNameTheValuesTheyEdit)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction = MakePlayAction();
			FSubsonicEventAction_GeneratorSourcePlay* Play = PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			auto IsTarget = [](const FKnobTarget& Target, EKnob Knob, int32 EntryIndex)
			{
				return Target.Knob == Knob && Target.EntryIndex == EntryIndex;
			};

			// Sound mode's bank edits the shared level, pitch and filters, and its one entry's window, fades and release.
			for (const EKnob Knob : { EKnob::Volume, EKnob::Pitch, EKnob::LowPass, EKnob::HighPass })
			{
				const TOptional<FKnobTarget> Target = GetBankKnobTarget(*Play, Knob);
				ASSERT_THAT(IsTrue(Target.IsSet() && IsTarget(*Target, Knob, INDEX_NONE)));
			}
			for (const EKnob Knob : { EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
			{
				const TOptional<FKnobTarget> Target = GetBankKnobTarget(*Play, Knob);
				ASSERT_THAT(IsTrue(Target.IsSet() && IsTarget(*Target, Knob, 0)));
			}

			// Its lane's level box is the shared Volume, as its knob is.
			ASSERT_THAT(IsTrue(IsTarget(GetLaneHandleTarget(*Play, EWaveformLaneHandle::Level, 0), EKnob::Volume, INDEX_NONE)));
			ASSERT_THAT(IsTrue(IsTarget(GetLaneHandleTarget(*Play, EWaveformLaneHandle::FadeIn, 0), EKnob::Attack, 0)));

			// A selector's bank leaves the time values to each wave's row, whose lane edits the wave's own values, its level
			// included.
			Play->Context.Sounds.Mode.InitializeAs<FSoundContainerMode_Shuffle>();
			for (const EKnob Knob : { EKnob::Volume, EKnob::Pitch, EKnob::LowPass, EKnob::HighPass })
			{
				const TOptional<FKnobTarget> Target = GetBankKnobTarget(*Play, Knob);
				ASSERT_THAT(IsTrue(Target.IsSet() && IsTarget(*Target, Knob, INDEX_NONE)));
			}
			for (const EKnob Knob : { EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
			{
				ASSERT_THAT(IsFalse(GetBankKnobTarget(*Play, Knob).IsSet()));
			}
			ASSERT_THAT(IsTrue(IsTarget(GetLaneHandleTarget(*Play, EWaveformLaneHandle::Level, 2), EKnob::Volume, 2)));
			ASSERT_THAT(IsTrue(IsTarget(GetLaneHandleTarget(*Play, EWaveformLaneHandle::FadeIn, 2), EKnob::Attack, 2)));
			ASSERT_THAT(IsTrue(IsTarget(GetLaneHandleTarget(*Play, EWaveformLaneHandle::FadeOut, 2), EKnob::Decay, 2)));
			ASSERT_THAT(IsTrue(IsTarget(GetLaneHandleTarget(*Play, EWaveformLaneHandle::WindowStart, 2), EKnob::Start, 2)));
			ASSERT_THAT(IsTrue(IsTarget(GetLaneHandleTarget(*Play, EWaveformLaneHandle::WindowEnd, 2), EKnob::Stop, 2)));
		}

		TEST_METHOD(LaneEnvelopeFollowsTheEntrysWindowAndFadesAtTheSharedLevel)
		{
			using namespace PlayActionCardModel;

			FSoundContainer Sounds;
			Sounds.ContainerMetadata.InitializeAs<FSoundContainerPlaybackMetadata>();
			Sounds.ContainerMetadata.GetMutable<FSoundContainerPlaybackMetadata>().Volume = -6.0f;
			FSoundContainerEntry& Entry = Sounds.SoundData.AddDefaulted_GetRef();
			Entry.Metadata.InitializeAs<FSoundContainerEntryPlaybackMetadata>();
			FSoundContainerEntryPlaybackMetadata& Values = Entry.Metadata.GetMutable<FSoundContainerEntryPlaybackMetadata>();
			Values.AttackTime = 0.5f;
			Values.DecayTime = 0.75f;
			Values.ReleaseTime = 2.0f;

			FWaveformLaneEnvelope Envelope = MakeLaneEnvelope(Sounds, 0, false);
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.501f, Envelope.LevelLinear, 0.001f)));
			ASSERT_THAT(IsTrue(Envelope.FadeInSeconds == 0.5f));

			// The decay fades the end of the window; the release applies on Stop, so it is never drawn.
			ASSERT_THAT(IsTrue(Envelope.FadeOutSeconds == 0.75f));

			// Without a Stop the window runs to the end of the wave.
			ASSERT_THAT(IsTrue(Envelope.StartSeconds == 0.0f));
			ASSERT_THAT(IsTrue(Envelope.EndSeconds < 0.0f));

			Values.StartTime = 0.25f;
			Values.StopTime = 1.5f;
			Envelope = MakeLaneEnvelope(Sounds, 0, false);
			ASSERT_THAT(IsTrue(Envelope.StartSeconds == 0.25f));
			ASSERT_THAT(IsTrue(Envelope.EndSeconds == 1.5f));

			// A selector's wave draws its own level stacked on the shared one, which Sound mode leaves out.
			Values.Volume = -6.0f;
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.501f, MakeLaneEnvelope(Sounds, 0, false).LevelLinear, 0.001f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.251f, MakeLaneEnvelope(Sounds, 0, true).LevelLinear, 0.001f)));

			// An entry without values draws the whole wave at the shared level.
			const FWaveformLaneEnvelope Missing = MakeLaneEnvelope(Sounds, 3, true);
			ASSERT_THAT(IsTrue(Missing.EndSeconds < 0.0f && Missing.StartSeconds == 0.0f && Missing.FadeInSeconds == 0.0f));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.501f, Missing.LevelLinear, 0.001f)));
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

			// A selector's lane draws its wave's level on top of the shared one, which comes off what the drag writes.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(6.0f, LaneHandleValueToKnobValue(EWaveformLaneHandle::Level, 1.0f, -6.0f), 0.001f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(0.0f, LaneHandleValueToKnobValue(EWaveformLaneHandle::Level, 0.501187f, -6.0f), 0.01f)));

			// A level typed in above the knob's range drags down from where it was at the press rather than jump to the top of
			// the range, and never past where it was.
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(11.5f, LaneHandleValueToKnobValue(EWaveformLaneHandle::Level, FMath::Pow(10.0f, 11.5f / 20.0f), 0.0f, 12.0f), 0.01f)));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(12.0f, LaneHandleValueToKnobValue(EWaveformLaneHandle::Level, FMath::Pow(10.0f, 13.0f / 20.0f), 0.0f, 12.0f), 0.01f)));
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

			const FKnobTarget SharedVolume = MakeTarget(EKnob::Volume, INDEX_NONE);
			const FKnobSpec Volume = GetKnobSpec(EKnob::Volume, WaveSeconds);
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			SSubsonicPlayActionCard::SetKnobValue(Context, SharedVolume, Volume, -6.0f);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			SSubsonicPlayActionCard::SetKnobValue(Context, SharedVolume, Volume, -6.0f);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, SharedVolume) == -6.0f));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, SharedVolume) == 0.0f));

			// A binding drives the field on commit, so the knob writes nothing.
			const FKnobTarget FirstAttack = MakeTarget(EKnob::Attack, 0);
			FSubsonicEventAction_GeneratorSourcePlay* MutablePlay = FindMutablePlay(*Collection, ActionHandle);
			ASSERT_THAT(IsNotNull(MutablePlay));
			MutablePlay->AddPropertyBinding(BoundParameterName, GetKnobPropertyPath(FirstAttack));
			SSubsonicPlayActionCard::SetKnobValue(Context, FirstAttack, GetKnobSpec(EKnob::Attack, WaveSeconds), 1.0f);
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
		}

		TEST_METHOD(EntryKnobsWriteOnlyTheirOwnWave)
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

			USoundWave* const Waves[] = { MakeWave(), MakeWave() };
			Waves[0]->Duration = 2.0f;
			Waves[1]->Duration = 4.0f;
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));

			// The second wave's window reaches past the first wave's end, as its knobs stop at its own length.
			const FKnobTarget SecondStart = MakeTarget(EKnob::Start, 1);
			const FKnobTarget SecondVolume = MakeTarget(EKnob::Volume, 1);
			SSubsonicPlayActionCard::SetKnobValue(Context, SecondStart, GetKnobSpec(EKnob::Start, GetKnobTimeLimit(*Play, 1)), 3.0f);
			SSubsonicPlayActionCard::SetKnobValue(Context, SecondVolume, GetKnobSpec(EKnob::Volume, 0.0f, true), -3.0f);

			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			const FSoundContainer& Sounds = Play->Context.Sounds;
			ASSERT_THAT(IsTrue(ReadKnobValue(Sounds, SecondStart) == 3.0f));
			ASSERT_THAT(IsTrue(ReadKnobValue(Sounds, MakeTarget(EKnob::Start, 0)) == 0.0f));
			ASSERT_THAT(IsTrue(ReadKnobValue(Sounds, SecondVolume) == -3.0f));
			ASSERT_THAT(IsTrue(IsKnobEdited(Sounds, SecondVolume)));
			ASSERT_THAT(IsFalse(IsKnobEdited(Sounds, MakeTarget(EKnob::Volume, 0))));
			ASSERT_THAT(IsFalse(IsKnobEdited(Sounds, MakeTarget(EKnob::Volume, INDEX_NONE))));
		}

		TEST_METHOD(KnobBindingWritesOneUndoableEditOnceConfirmed)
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
			SSubsonicPlayActionCard::SetSound(Context, MakeWave());

			// Collection parameters for the shared level and the entry's fade-in.
			const FName AttackParameterName = "AttackParameter";
			FInstancedPropertyBag& CollectionParameters = Collection->GetMutableDefinition().GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty(BoundParameterName, EPropertyBagPropertyType::Float);
			CollectionParameters.AddProperty(AttackParameterName, EPropertyBagPropertyType::Float);
			CollectionParameters.SetValueFloat(BoundParameterName, -9.0f);
			CollectionParameters.SetValueFloat(AttackParameterName, 0.5f);

			bool bConfirms = false;
			Context.OnConfirmBindingEdit = FOnConfirmBindingEdit::CreateLambda([&bConfirms]()
			{
				return bConfirms;
			});

			// Refused, the binding writes nothing.
			const FKnobTarget SharedVolume = MakeTarget(EKnob::Volume, INDEX_NONE);
			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			SSubsonicPlayActionCard::SetKnobBinding(Context, SharedVolume, BoundParameterName);
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, SharedVolume)));

			// Confirmed, it is one edit, and the value takes the parameter's, as an Inspector binding does.
			bConfirms = true;
			SSubsonicPlayActionCard::SetKnobBinding(Context, SharedVolume, BoundParameterName);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->GetBoundParameterForProperty(GetKnobPropertyPath(SharedVolume)) == BoundParameterName));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, SharedVolume) == -9.0f));

			// The parameter it is bound to already, and a read-only row, write nothing.
			SSubsonicPlayActionCard::SetKnobBinding(Context, SharedVolume, BoundParameterName);
			FActionEventViewContext ReadOnlyContext = Context;
			ReadOnlyContext.bIsReadOnly = true;
			SSubsonicPlayActionCard::RemoveKnobBinding(ReadOnlyContext, SharedVolume);
			SSubsonicPlayActionCard::SetKnobBinding(ReadOnlyContext, MakeTarget(EKnob::Pitch, INDEX_NONE), BoundParameterName);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));

			// An entry's value binds through its entry, and takes the parameter's value inside the entry's metadata.
			const FKnobTarget FirstAttack = MakeTarget(EKnob::Attack, 0);
			SSubsonicPlayActionCard::SetKnobBinding(Context, FirstAttack, AttackParameterName);
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer.GetUndoableTransactionCount()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, FirstAttack)));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, FirstAttack) == 0.5f));

			// Unbinding is one edit, which undo takes back.
			SSubsonicPlayActionCard::RemoveKnobBinding(Context, SharedVolume);
			ASSERT_THAT(AreEqual(TransactionCount + 3, TransactionBuffer.GetUndoableTransactionCount()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsFalse(IsKnobBound(*Play, SharedVolume)));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, SharedVolume)));
		}

		TEST_METHOD(AddedWavesFillAnEmptyEntryFirst)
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

			FInstancedPropertyBag& CollectionParameters = Collection->GetMutableDefinition().GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty(BoundParameterName, EPropertyBagPropertyType::Float);
			CollectionParameters.SetValueFloat(BoundParameterName, 0.75f);

			// Sound mode's empty entry, kept by a binding on its fade in, takes the first wave added rather than stay ahead of
			// the new waves as a row no play picks; the binding and its value go with it.
			const FKnobTarget FirstAttack = MakeTarget(EKnob::Attack, 0);
			SSubsonicPlayActionCard::SetKnobBinding(Context, FirstAttack, BoundParameterName);
			USoundWave* FirstWave = MakeWave();
			USoundWave* SecondWave = MakeWave();
			const TArray<USoundWave*> NewWaves = { FirstWave, SecondWave };
			SSubsonicPlayActionCard::AddWaves(Context, NewWaves);
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(Play->Context.IsSoundMode<FSoundContainerMode_Selector>()));
			ASSERT_THAT(AreEqual(2, Play->Context.Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(GetEntrySound(*Play, 0) == FirstWave));
			ASSERT_THAT(IsTrue(GetEntrySound(*Play, 1) == SecondWave));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, FirstAttack)));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, FirstAttack) == 0.75f));
		}

		TEST_METHOD(ATimeKnobBindsBeforeASoundIsPicked)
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

			FInstancedPropertyBag& CollectionParameters = Collection->GetMutableDefinition().GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty(BoundParameterName, EPropertyBagPropertyType::Float);
			CollectionParameters.SetValueFloat(BoundParameterName, 0.75f);

			// Sound mode's one entry is there before any sound, so the binding resolves and the knob takes the value.
			const FKnobTarget FirstAttack = MakeTarget(EKnob::Attack, 0);
			SSubsonicPlayActionCard::SetKnobBinding(Context, FirstAttack, BoundParameterName);
			const FSubsonicEventAction_GeneratorSourcePlay* Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(IsEntryEmpty(*Play, 0)));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, FirstAttack)));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, FirstAttack) == 0.75f));

			// Picking a sound later keeps both the binding and the value.
			SSubsonicPlayActionCard::SetSound(Context, MakeWave());
			Play = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(IsTrue(IsKnobBound(*Play, FirstAttack)));
			ASSERT_THAT(IsTrue(ReadKnobValue(Play->Context.Sounds, FirstAttack) == 0.75f));
		}

		TEST_METHOD(ALoopGraysOutTheKnobsItNeverReaches)
		{
			using namespace PlayActionCardModel;

			// Play Sound's type is private to SubsonicEngine, so it is found by name and set to Loop through reflection.
			const UScriptStruct* PlaySoundStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/SubsonicEngine.SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlaySoundStruct));
			CA_ASSUME(PlaySoundStruct);
			const FProperty* PlaybackModeProperty = PlaySoundStruct->FindPropertyByName("PlaybackMode");
			ASSERT_THAT(IsNotNull(PlaybackModeProperty));
			CA_ASSUME(PlaybackModeProperty);
			TInstancedStruct<Core::FSubsonicEventActionBase> PlaySound;
			PlaySound.InitializeAsScriptStruct(PlaySoundStruct);
			*PlaybackModeProperty->ContainerPtrToValuePtr<ESubsonicPlaybackMode>(PlaySound.GetMutableMemory()) = ESubsonicPlaybackMode::Loop;

			// Play Sound's loop plays the whole wave: it has no window end, or fade out to it, whose knobs stay but gray out,
			// and its later passes play the wave before the start, which its lane shows.
			const TOptional<FCardAction> LoopingSound = FindCardAction(PlaySound.Get(), *PlaySoundStruct);
			ASSERT_THAT(IsTrue(LoopingSound.IsSet()));
			for (const EKnob Knob : { EKnob::Stop, EKnob::Decay })
			{
				ASSERT_THAT(IsTrue(IsKnobAppliedByRules(*LoopingSound, Knob)));
				ASSERT_THAT(IsFalse(IsKnobApplied(*LoopingSound, Knob)));
				ASSERT_THAT(IsTrue(GetBankKnobTarget(*LoopingSound, Knob).IsSet()));
			}
			ASSERT_THAT(IsTrue(IsKnobApplied(*LoopingSound, EKnob::Start)));
			ASSERT_THAT(IsTrue(IsKnobApplied(*LoopingSound, EKnob::Attack)));
			const FWaveformLaneEnvelope SoundLane = MakeCardLaneEnvelope(*LoopingSound, 0);
			ASSERT_THAT(IsTrue(SoundLane.EndSeconds < 0.0f));
			ASSERT_THAT(IsFalse(SoundLane.bHasWindowEnd));
			ASSERT_THAT(IsFalse(SoundLane.bHasFadeOut));
			ASSERT_THAT(IsTrue(SoundLane.bPlaysBeforeStart));

			// Play Source loops the whole wave too, so it leaves out the window's end and the fade out to it the same way, and
			// plays the wave before the start on its later passes.
			// Play Source's virtual functions are not exported, so it is made through reflection too.
			TInstancedStruct<Core::FSubsonicEventActionBase> PlaySourceAction;
			PlaySourceAction.InitializeAsScriptStruct(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			FSubsonicEventAction_GeneratorSourcePlay* PlaySource = PlaySourceAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(PlaySource));
			CA_ASSUME(PlaySource);
			PlaySource->PlaybackMode = ESubsonicPlaybackMode::Loop;
			for (const EKnob Knob : { EKnob::Stop, EKnob::Decay })
			{
				ASSERT_THAT(IsTrue(IsKnobAppliedByRules(FCardAction(*PlaySource), Knob)));
				ASSERT_THAT(IsFalse(IsKnobApplied(FCardAction(*PlaySource), Knob)));
			}
			ASSERT_THAT(IsTrue(IsKnobApplied(FCardAction(*PlaySource), EKnob::Start)));
			const FWaveformLaneEnvelope SourceLane = MakeCardLaneEnvelope(FCardAction(*PlaySource), 0);
			ASSERT_THAT(IsFalse(SourceLane.bHasWindowEnd));
			ASSERT_THAT(IsFalse(SourceLane.bHasFadeOut));
			ASSERT_THAT(IsTrue(SourceLane.bPlaysBeforeStart));

			// One Shot applies them again.
			PlaySource->PlaybackMode = ESubsonicPlaybackMode::OneShot;
			ASSERT_THAT(IsTrue(IsKnobApplied(FCardAction(*PlaySource), EKnob::Stop)));
			ASSERT_THAT(IsTrue(IsKnobApplied(FCardAction(*PlaySource), EKnob::Decay)));
			const FWaveformLaneEnvelope OneShotLane = MakeCardLaneEnvelope(FCardAction(*PlaySource), 0);
			ASSERT_THAT(IsTrue(OneShotLane.bHasFadeOut));
			ASSERT_THAT(IsTrue(OneShotLane.bHasWindowEnd));
			ASSERT_THAT(IsFalse(OneShotLane.bPlaysBeforeStart));
		}

		TEST_METHOD(APlaySoundCardEditsItsContainerWithoutARelease)
		{
			using namespace PlayActionCardModel;
			using namespace PlayActionCardModelTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			// Play Sound's type is private to SubsonicEngine, so it is found by name, as the card's registration finds it.
			const UScriptStruct* PlaySoundStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/SubsonicEngine.SubsonicEventAction_ActiveSoundPlay"));
			ASSERT_THAT(IsNotNull(PlaySoundStruct));
			CA_ASSUME(PlaySoundStruct);
			ASSERT_THAT(IsNotNull(FSubsonicActionEventViewRegistry::Get().MakeCustomization(PlaySoundStruct).Get()));

			// The card's paths are the container's, Context.Sounds, and it leaves out the release a sound does not apply.
			// It keeps the window's end and the fade out, which a timer applies.
			TInstancedStruct<Core::FSubsonicEventActionBase> PlaySound;
			PlaySound.InitializeAsScriptStruct(PlaySoundStruct);
			const TOptional<FCardAction> NewAction = FindCardAction(PlaySound.Get(), *PlaySoundStruct);
			ASSERT_THAT(IsTrue(NewAction.IsSet()));
			ASSERT_THAT(AreEqual(FName("Context.Sounds"), NewAction->Consumer.ContainerPath));
			ASSERT_THAT(AreEqual(FName("Context.Sounds.SoundData[0].SoundWave"), GetSoundPropertyPath(*NewAction)));
			ASSERT_THAT(AreEqual(FName("Context.Sounds.SoundData[1].Metadata.AttackTime"), GetKnobPropertyPath(NewAction->Consumer.ContainerPath, MakeTarget(EKnob::Attack, 1))));
			ASSERT_THAT(IsTrue(HasCard(*NewAction)));
			for (const EKnob Knob : { EKnob::Volume, EKnob::Pitch, EKnob::LowPass, EKnob::HighPass, EKnob::Attack, EKnob::Decay, EKnob::Release, EKnob::Start, EKnob::Stop })
			{
				ASSERT_THAT(AreEqual(Knob != EKnob::Release, IsKnobApplied(*NewAction, Knob)));
			}
			ASSERT_THAT(IsFalse(GetBankKnobTarget(*NewAction, EKnob::Release).IsSet()));
			ASSERT_THAT(IsTrue(GetBankKnobTarget(*NewAction, EKnob::Stop).IsSet()));
			ASSERT_THAT(IsTrue(GetBankKnobTarget(*NewAction, EKnob::Decay).IsSet()));
			ASSERT_THAT(IsTrue(GetBankKnobTarget(*NewAction, EKnob::Start).IsSet()));

			// The card's edits reach the action's container: two waves make a selector, each wave's window start sets its
			// own entry, and Remove Wave moves the later entry down with its values.
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(TestEventName);
			const Core::FEventHandle EventHandle = { .Collection = Collection->GetHandle(), .EventName = TestEventName };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			CA_ASSUME(ActionDefinition);
			ActionDefinition->SetAction(PlaySound);
			FActionEventViewContext Context;
			Context.ActionHandle = { .Event = EventHandle, .Index = 0 };
			Context.Collection = Collection;

			USoundWave* const Waves[] = { MakeWave(), MakeWave() };
			SSubsonicPlayActionCard::AddWaves(Context, Waves);
			SSubsonicPlayActionCard::SetKnobValue(Context, MakeTarget(EKnob::Start, 1), GetKnobSpec(EKnob::Start, WaveSeconds), 0.25f);
			const TOptional<FCardAction> Added = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Added.IsSet()));
			ASSERT_THAT(IsTrue(Added->Sounds.IsMode<FSoundContainerMode_Selector>()));
			ASSERT_THAT(AreEqual(2, Added->Sounds.SoundData.Num()));
			ASSERT_THAT(IsNotNull(Added->Sounds.GetEntryMetadata<FSoundContainerEntryPlaybackMetadata>(0)));
			ASSERT_THAT(IsTrue(ReadKnobValue(Added->Sounds, MakeTarget(EKnob::Start, 1)) == 0.25f));

			// A window end and a fade out draw on the entry's lane, as the sound applies them.
			Core::FSubsonicEventActionDefinition* MutableDefinition = Definition.FindMutableAction(Context.ActionHandle);
			Core::FSubsonicEventActionBase* MutableAction = MutableDefinition ? MutableDefinition->GetMutableActionBase() : nullptr;
			ASSERT_THAT(IsNotNull(MutableAction));
			CA_ASSUME(MutableAction);
			const FSoundContainerConsumer* Consumer = nullptr;
			FSoundContainer* MutableSounds = FindMutableCardSounds(*MutableAction, *PlaySoundStruct, Consumer);
			ASSERT_THAT(IsNotNull(MutableSounds));
			CA_ASSUME(MutableSounds);
			FSoundContainerEntryPlaybackMetadata* Entry = MutableSounds->GetMutableEntryMetadata<FSoundContainerEntryPlaybackMetadata>(1);
			ASSERT_THAT(IsNotNull(Entry));
			CA_ASSUME(Entry);
			Entry->StopTime = 1.5f;
			Entry->DecayTime = 0.5f;
			const TOptional<FCardAction> Authored = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Authored.IsSet()));
			const FWaveformLaneEnvelope Envelope = MakeCardLaneEnvelope(*Authored, 1);
			ASSERT_THAT(IsTrue(Envelope.StartSeconds == 0.25f));
			ASSERT_THAT(IsTrue(Envelope.EndSeconds == 1.5f));
			ASSERT_THAT(IsTrue(Envelope.FadeOutSeconds == 0.5f));

			SSubsonicPlayActionCard::RemoveWave(Context, 0);
			const TOptional<FCardAction> Removed = FindCardAction(Context);
			ASSERT_THAT(IsTrue(Removed.IsSet()));
			ASSERT_THAT(AreEqual(1, Removed->Sounds.SoundData.Num()));
			ASSERT_THAT(IsTrue(Removed->Sounds.SoundData[0].SoundWave.Get() == Waves[1]));
			ASSERT_THAT(IsTrue(ReadKnobValue(Removed->Sounds, MakeTarget(EKnob::Start, 0)) == 0.25f));
		}
	};
} // namespace UE::Subsonic::Editor::Test
