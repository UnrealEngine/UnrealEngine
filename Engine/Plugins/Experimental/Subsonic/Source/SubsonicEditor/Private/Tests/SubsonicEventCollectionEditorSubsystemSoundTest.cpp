// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetToolsModule.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "CQTest.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "IAssetTools.h"
#include "MetasoundSource.h"
#include "ObjectTools.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "SoundControlBus.h"
#include "SoundControlBusMix.h"
#include "SSubsonicPlayActionCard.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicActionEventViewCustomization.h"
#include "SubsonicControlBusMixActionEventViewCustomization.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystem.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SubsonicSoundContainer.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Package.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"

#include <initializer_list>

namespace UE::Subsonic::Editor::Test
{
	namespace EventCollectionEditorSubsystemSoundTestPrivate
	{
		const FName PlayEventName = "Play";
		const FName GainParameterName = "Gain";
		const FName WaveParameterName = "WaveParameter";
		const FName SoundsParameterName = "SoundsParameter";
		const FName ContainerPath = "Context.Sounds";
		const FName PermissionOwner = "SubsonicEventCollectionEditorSubsystemSoundTest";
		const TCHAR* HiddenFolder = TEXT("/Game/SubsonicEventCollectionEditorSubsystemSoundTest");
		const TCHAR* ReadOnlyFolder = TEXT("/Game/SubsonicEventCollectionEditorSubsystemSoundTestReadOnly");

		// Transactional; Modify records nothing without it.
		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
		}

		USoundWave* MakeWave()
		{
			return NewObject<USoundWave>(GetTransientPackage());
		}

		// Play Sound's type is private to SubsonicEngine, so it is found by name.
		UScriptStruct* FindPlaySoundStruct()
		{
			return FindObject<UScriptStruct>(nullptr, TEXT("/Script/SubsonicEngine.SubsonicEventAction_ActiveSoundPlay"));
		}

		Core::FActionHandle MakeActionHandle(const USubsonicEventCollection& Collection, int32 ActionIndex = 0)
		{
			return Core::FActionHandle { .Event = { .Collection = Collection.GetHandle(), .EventName = PlayEventName }, .Index = ActionIndex };
		}

		FActionEventViewContext MakeContext(USubsonicEventCollection& Collection, int32 ActionIndex = 0)
		{
			FActionEventViewContext Context;
			Context.ActionHandle = MakeActionHandle(Collection, ActionIndex);
			Context.Collection = &Collection;
			return Context;
		}

		Core::FSubsonicEventActionDefinition* FindMutableActionDefinition(USubsonicEventCollection& Collection, int32 ActionIndex = 0)
		{
			return Collection.GetMutableDefinition().FindMutableAction(MakeActionHandle(Collection, ActionIndex));
		}

		// The action itself, for a test to set up what no script call makes.
		template <typename ActionType>
		const ActionType* FindCardActionDefinitionAs(const USubsonicEventCollection& Collection, int32 ActionIndex = 0)
		{
			const Core::FSubsonicEventActionDefinition* Definition = Collection.GetDefinition().FindAction(MakeActionHandle(Collection, ActionIndex));
			return Definition ? Definition->GetAction().GetPtr<ActionType>() : nullptr;
		}

		Core::FSubsonicEventActionBase* FindMutableAction(USubsonicEventCollection& Collection, int32 ActionIndex = 0)
		{
			Core::FSubsonicEventActionDefinition* Definition = FindMutableActionDefinition(Collection, ActionIndex);
			return Definition ? Definition->GetMutableActionBase() : nullptr;
		}

		// The card of the action, Play Source's or Play Sound's; unset when the action is missing or plays no container.
		TOptional<PlayActionCardModel::FCardAction> FindCardAction(const USubsonicEventCollection& Collection, int32 ActionIndex = 0)
		{
			const Core::FSubsonicEventActionDefinition* Definition = Collection.GetDefinition().FindAction(MakeActionHandle(Collection, ActionIndex));
			const UScriptStruct* ActionStruct = Definition ? Definition->GetAction().GetScriptStruct() : nullptr;
			if (!ActionStruct)
			{
				return { };
			}
			return PlayActionCardModel::FindCardAction(Definition->GetAction().Get(), *ActionStruct);
		}

		// The action's sound container for a test to set up; null when the action is missing or plays none.
		FSoundContainer* FindMutableSounds(USubsonicEventCollection& Collection, int32 ActionIndex = 0)
		{
			Core::FSubsonicEventActionDefinition* Definition = FindMutableActionDefinition(Collection, ActionIndex);
			Core::FSubsonicEventActionBase* Action = Definition ? Definition->GetMutableActionBase() : nullptr;
			const UScriptStruct* ActionStruct = Definition ? Definition->GetAction().GetScriptStruct() : nullptr;
			const FSoundContainerConsumer* Consumer = nullptr;
			return Action && ActionStruct ? PlayActionCardModel::FindMutableCardSounds(*Action, *ActionStruct, Consumer) : nullptr;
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

		// Collection parameters a binding on a playback value, an entry's wave or the whole container can name without going stale.
		void AddParameters(USubsonicEventCollection& Collection)
		{
			FInstancedPropertyBag& Parameters = Collection.GetMutableDefinition().GetMutableParameters().GetParameters();
			Parameters.AddProperty(GainParameterName, EPropertyBagPropertyType::Float);
			Parameters.AddProperty(WaveParameterName, EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			Parameters.AddProperty(SoundsParameterName, EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct());
		}

		const FSubsonicActionDescription* FindActionDescription(const FSubsonicEventCollectionDescription& Description, int32 ActionIndex = 0)
		{
			const FSubsonicEventDescription* Event = Description.Events.FindByPredicate([](const FSubsonicEventDescription& Candidate) { return Candidate.Name == PlayEventName; });
			if (!Event || !Event->Actions.IsValidIndex(ActionIndex))
			{
				return nullptr;
			}
			return &Event->Actions[ActionIndex];
		}

		// The action's mode type, or null when the action is missing, so a comparison fails rather than crashes.
		const UScriptStruct* GetSoundMode(const USubsonicEventCollection& Collection)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction(Collection);
			if (!Action)
			{
				return nullptr;
			}
			return Action->Sounds.Mode.GetScriptStruct();
		}

		bool IsSelector(const USubsonicEventCollection& Collection)
		{
			const UScriptStruct* Mode = GetSoundMode(Collection);
			return Mode && Mode->IsChildOf(FSoundContainerMode_Selector::StaticStruct());
		}

		// The action's entry count, or INDEX_NONE when the action is missing.
		int32 GetEntryCount(const USubsonicEventCollection& Collection)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction(Collection);
			if (!Action)
			{
				return INDEX_NONE;
			}
			return Action->Sounds.SoundData.Num();
		}

		// The wave of the entry at EntryIndex, or null when there is no such entry.
		const USoundWave* GetEntryWave(const USubsonicEventCollection& Collection, int32 EntryIndex)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction(Collection);
			if (!Action || !Action->Sounds.SoundData.IsValidIndex(EntryIndex))
			{
				return nullptr;
			}
			return Action->Sounds.SoundData[EntryIndex].SoundWave.Get();
		}

		// The parameter a binding on Path names, or None when the action is missing or Path is unbound.
		FName GetBoundParameter(const USubsonicEventCollection& Collection, FName Path)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction(Collection);
			if (!Action)
			{
				return NAME_None;
			}
			const Core::FSubsonicEventActionBase* ActionBase = Action->Action;
			return ActionBase ? ActionBase->GetBoundParameterForProperty(Path) : NAME_None;
		}

		FName MakeVolumePath(int32 EntryIndex)
		{
			return PlayActionCardModel::GetKnobPropertyPath(ContainerPath, { .Knob = PlayActionCardModel::EKnob::Volume, .EntryIndex = EntryIndex });
		}

		// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
		FString CaptureRaisedError(TFunction<void()>&& Call)
		{
			FScopedScriptExceptionCapture Capture;
			FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
			return Capture.GetCapturedMessage();
		}

		// Each expected pattern must match only its own error; a pattern that matches two errors claims both log lines.
		FString CaptureError(FAutomationTestBase& TestRunner, const FString& Expected, TFunction<void()>&& Call)
		{
			TestRunner.AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			return CaptureRaisedError(MoveTemp(Call));
		}

		// Starting states the parity tests run each edit from, set on the action directly so both collections match.
		enum class EStart : uint8
		{
			SoundWithWave,
			SoundEmpty,
			SoundEmptyWithBoundValue,
			RandomWithWaves,
			ShuffleWithWaves,
			RandomWithBoundWave
		};

		const EStart AllStarts[] = { EStart::SoundWithWave, EStart::SoundEmpty, EStart::SoundEmptyWithBoundValue, EStart::RandomWithWaves, EStart::ShuffleWithWaves, EStart::RandomWithBoundWave };

		// False when the action is missing or plays no container.
		bool ApplyStart(USubsonicEventCollection& Collection, EStart Start, USoundWave* First, USoundWave* Second)
		{
			using namespace PlayActionCardModel;

			Core::FSubsonicEventActionDefinition* Definition = FindMutableActionDefinition(Collection);
			Core::FSubsonicEventActionBase* Action = Definition ? Definition->GetMutableActionBase() : nullptr;
			const UScriptStruct* ActionStruct = Definition ? Definition->GetAction().GetScriptStruct() : nullptr;
			FSoundContainer* Sounds = FindMutableSounds(Collection);
			if (!Action || !ActionStruct || !Sounds)
			{
				return false;
			}

			switch (Start)
			{
				case EStart::SoundWithWave:
					ApplySound(*Action, *ActionStruct, First);
					WriteKnobValue(*Sounds, { .Knob = EKnob::Attack, .EntryIndex = 0 }, 0.25f);
					break;

				case EStart::SoundEmpty:
					ApplySound(*Action, *ActionStruct, nullptr);
					break;

				case EStart::SoundEmptyWithBoundValue:
					ApplySound(*Action, *ActionStruct, nullptr);
					Action->AddPropertyBinding(GainParameterName, MakeVolumePath(0));
					break;

				case EStart::RandomWithWaves:
				case EStart::ShuffleWithWaves:
				case EStart::RandomWithBoundWave:
					if (Start == EStart::ShuffleWithWaves)
					{
						Sounds->Mode.InitializeAs<FSoundContainerMode_Shuffle>();
					}
					else
					{
						Sounds->Mode.InitializeAs<FSoundContainerMode_Random>();
					}

					// A bound wave's entry starts empty, as the parameter's default leaves it.
					if (Start == EStart::RandomWithBoundWave)
					{
						SetEntries(*Sounds, { nullptr, Second });
						Action->AddPropertyBinding(WaveParameterName, SoundContainer::MakeWavePropertyPath(ContainerPath, 0));
					}
					else
					{
						SetEntries(*Sounds, { First, Second });
					}
					ConformSounds(*Action, *ActionStruct);
					WriteKnobValue(*Sounds, { .Knob = EKnob::Volume, .EntryIndex = 1 }, -3.0f);
					break;
			}
			return true;
		}
	} // namespace EventCollectionEditorSubsystemSoundTestPrivate

	TEST_CLASS_WITH_FLAGS(EventCollectionEditorSubsystemSoundTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		USubsonicEventCollectionEditorSubsystem* Subsystem = nullptr;
		TUniquePtr<FScopedTestTransactionBuffer> TransactionBuffer;

		BEFORE_EACH()
		{
			ASSERT_THAT(IsNotNull(GEditor));
			Subsystem = GEditor->GetEditorSubsystem<USubsonicEventCollectionEditorSubsystem>();
			ASSERT_THAT(IsNotNull(Subsystem));
			TransactionBuffer = MakeUnique<FScopedTestTransactionBuffer>();
		}

		AFTER_EACH()
		{
			TransactionBuffer.Reset();
		}

		int32 GetTransactionCount() const
		{
			return TransactionBuffer ? TransactionBuffer->GetUndoableTransactionCount() : INDEX_NONE;
		}

		USubsonicEventCollection* MakeCollectionWithAction(const UScriptStruct* ActionType)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddParameters(*Collection);
			Subsystem->AddEvent(Collection, PlayEventName);
			Subsystem->AddAction(Collection, PlayEventName, const_cast<UScriptStruct*>(ActionType));
			return Collection;
		}

		USubsonicEventCollection* MakeCollectionWithPlay()
		{
			return MakeCollectionWithAction(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
		}

		// Play Source's type, and Play Sound's when it is found, the two actions that play from a container.
		TArray<const UScriptStruct*> GetContainerActionTypes()
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			TArray<const UScriptStruct*> Types = { FSubsonicEventAction_GeneratorSourcePlay::StaticStruct() };
			const UScriptStruct* PlaySoundStruct = FindPlaySoundStruct();
			if (PlaySoundStruct)
			{
				Types.Add(PlaySoundStruct);
			}
			return Types;
		}

		// A copy, as DescribeEventCollection returns its description by value. Empty when the action is missing.
		FSubsonicActionDescription DescribeAction(USubsonicEventCollection* Collection, int32 ActionIndex = 0)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const FSubsonicEventCollectionDescription Description = Subsystem->DescribeEventCollection(Collection);
			const FSubsonicActionDescription* Action = FindActionDescription(Description, ActionIndex);
			return Action ? *Action : FSubsonicActionDescription();
		}

		// The exported action text and bindings DescribeEventCollection reports, for comparing a script edit with the card's.
		bool DescribesSameAction(USubsonicEventCollection* Expected, USubsonicEventCollection* Actual, const FString& Case)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const FSubsonicEventCollectionDescription ExpectedDescription = Subsystem->DescribeEventCollection(Expected);
			const FSubsonicEventCollectionDescription ActualDescription = Subsystem->DescribeEventCollection(Actual);
			const FSubsonicActionDescription* ExpectedAction = FindActionDescription(ExpectedDescription);
			const FSubsonicActionDescription* ActualAction = FindActionDescription(ActualDescription);
			if (!ExpectedAction || !ActualAction)
			{
				AddError(FString::Printf(TEXT("%s: an action is missing"), *Case));
				return false;
			}

			const bool bSameProperties = ExpectedAction->Properties.OrderIndependentCompareEqual(ActualAction->Properties);
			const bool bSameBindings = ExpectedAction->Bindings.OrderIndependentCompareEqual(ActualAction->Bindings);
			if (!bSameProperties || !bSameBindings)
			{
				const FString* ExpectedContext = ExpectedAction->Properties.Find("Context");
				const FString* ActualContext = ActualAction->Properties.Find("Context");
				const FString ExpectedText = ExpectedContext ? *ExpectedContext : TEXT("none");
				const FString ActualText = ActualContext ? *ActualContext : TEXT("none");
				AddError(FString::Printf(TEXT("%s\nCard: %s\nScript: %s"), *Case, *ExpectedText, *ActualText));
			}
			return bSameProperties && bSameBindings;
		}

		TEST_METHOD(SetContainerSoundMatchesTheCardOnEachConsumerFromEachStart)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const TArray<const UScriptStruct*> ActionTypes = GetContainerActionTypes();
			ASSERT_THAT(AreEqual(2, ActionTypes.Num()));
			USoundWave* First = MakeWave();
			USoundWave* Second = MakeWave();
			// A transient MetaSound has no graph to register, which MetaSound reports.
			TestRunner->AddExpectedMessagePlain(TEXT("Registration failed for MetaSound node class"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
			UMetaSoundSource* MetaSound = NewObject<UMetaSoundSource>(GetTransientPackage());
			USoundWave* const Sounds[] = { MakeWave(), MetaSound, nullptr };
			for (const UScriptStruct* ActionType : ActionTypes)
			{
				for (const EStart Start : AllStarts)
				{
					// A sound is never set over a bound first wave (see the refusal test).
					if (Start == EStart::RandomWithBoundWave)
					{
						continue;
					}

					for (USoundWave* Sound : Sounds)
					{
						const FString Case = FString::Printf(TEXT("%s from start %d to %s"), *ActionType->GetName(), static_cast<int32>(Start), *GetNameSafe(Sound));
						USubsonicEventCollection* CardCollection = MakeCollectionWithAction(ActionType);
						USubsonicEventCollection* ScriptCollection = MakeCollectionWithAction(ActionType);
						ASSERT_THAT(IsTrue(ApplyStart(*CardCollection, Start, First, Second)));
						ASSERT_THAT(IsTrue(ApplyStart(*ScriptCollection, Start, First, Second)));

						SSubsonicPlayActionCard::SetSound(MakeContext(*CardCollection), Sound);
						Subsystem->SetContainerSound(ScriptCollection, PlayEventName, 0, Sound);

						ASSERT_THAT(IsTrue(DescribesSameAction(CardCollection, ScriptCollection, Case)));
						ASSERT_THAT(IsTrue(GetSoundMode(*ScriptCollection) == FSoundContainerMode_Sound::StaticStruct()));
						ASSERT_THAT(IsTrue(GetEntryWave(*ScriptCollection, 0) == Sound));
					}
				}
			}
		}

		TEST_METHOD(SetContainerSoundSetsAMetaSoundOnEachConsumerInOneUndoableEdit)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const TArray<const UScriptStruct*> ActionTypes = GetContainerActionTypes();
			ASSERT_THAT(AreEqual(2, ActionTypes.Num()));
			for (const UScriptStruct* ActionType : ActionTypes)
			{
				USubsonicEventCollection* Collection = MakeCollectionWithAction(ActionType);
				USoundWave* Wave = MakeWave();
				// A transient MetaSound has no graph to register, which MetaSound reports.
				TestRunner->AddExpectedMessagePlain(TEXT("Registration failed for MetaSound node class"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
				UMetaSoundSource* MetaSound = NewObject<UMetaSoundSource>(GetTransientPackage());

				Subsystem->SetContainerSound(Collection, PlayEventName, 0, Wave);
				ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 0) == Wave));

				const int32 TransactionCount = GetTransactionCount();
				Subsystem->SetContainerSound(Collection, PlayEventName, 0, MetaSound);
				ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));
				ASSERT_THAT(AreEqual(1, GetEntryCount(*Collection)));
				ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 0) == MetaSound));

				// Setting the sound it holds writes nothing.
				Subsystem->SetContainerSound(Collection, PlayEventName, 0, MetaSound);
				ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 0) == Wave));
				ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
				ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 0) == MetaSound));

				Subsystem->SetContainerSound(Collection, PlayEventName, 0, nullptr);
				ASSERT_THAT(AreEqual(1, GetEntryCount(*Collection)));
				ASSERT_THAT(IsNull(GetEntryWave(*Collection, 0)));
			}
		}

		TEST_METHOD(SetContainerSoundRefusesOtherActionsUnplayableSoundsAndABoundSound)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const TArray<const UScriptStruct*> ActionTypes = GetContainerActionTypes();
			ASSERT_THAT(AreEqual(2, ActionTypes.Num()));
			for (const UScriptStruct* ActionType : ActionTypes)
			{
				const FString ActionName = ActionType->GetDisplayNameText().ToString();
				USubsonicEventCollection* Collection = MakeCollectionWithAction(ActionType);
				Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());

				FString Error = CaptureError(*TestRunner, TEXT("SetContainerSound: action 1 of event 'Play' is a Stop Source, which plays no sounds of its own"), [this, Collection]()
				{
					Subsystem->SetContainerSound(Collection, PlayEventName, 1, MakeWave());
				});
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("use a Play Source or a Play Sound"))));

				USoundWaveProcedural* ProceduralSound = NewObject<USoundWaveProcedural>(GetTransientPackage());
				Error = CaptureError(*TestRunner, FString::Printf(TEXT("which a %s can't play"), *ActionName), [this, Collection, ProceduralSound]()
				{
					Subsystem->SetContainerSound(Collection, PlayEventName, 0, ProceduralSound);
				});
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("use a Sound Wave or a MetaSound"))));

				// SetAction runs the same check on a copy whose Sound mode sound the action can't play.
				FInstancedStruct Copy = Subsystem->GetAction(Collection, PlayEventName, 0);
				Core::FSubsonicEventActionBase* CopyAction = Copy.GetMutablePtr<Core::FSubsonicEventActionBase>();
				ASSERT_THAT(IsNotNull(CopyAction));
				const FSoundContainerConsumer* CopyConsumer = nullptr;
				FSoundContainer* CopySounds = PlayActionCardModel::FindMutableCardSounds(*CopyAction, *Copy.GetScriptStruct(), CopyConsumer);
				ASSERT_THAT(IsNotNull(CopySounds));
				ASSERT_THAT(IsTrue(CopySounds->IsMode<FSoundContainerMode_Sound>()));
				if (CopySounds->SoundData.IsEmpty())
				{
					CopySounds->SoundData.AddDefaulted();
				}
				CopySounds->SoundData[0].SoundWave = ProceduralSound;
				const int32 CountBeforeSetAction = GetTransactionCount();
				Error = CaptureError(*TestRunner, FString::Printf(TEXT("which a %s can't play"), *ActionName), [this, Collection, &Copy]()
				{
					Subsystem->SetAction(Collection, PlayEventName, 0, Copy);
				});
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetAction"))));
				ASSERT_THAT(AreEqual(CountBeforeSetAction, GetTransactionCount()));

				Core::FSubsonicEventActionBase* Action = FindMutableAction(*Collection);
				ASSERT_THAT(IsNotNull(Action));
				Action->AddPropertyBinding(WaveParameterName, SoundContainer::MakeWavePropertyPath(ContainerPath, 0));
				const int32 TransactionCount = GetTransactionCount();
				Error = CaptureError(*TestRunner, TEXT("SetContainerSound: the sound is bound to parameter 'WaveParameter'"), [this, Collection]()
				{
					Subsystem->SetContainerSound(Collection, PlayEventName, 0, MakeWave());
				});
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("change the parameter's value instead"))));

				Action->RemovePropertyBinding(SoundContainer::MakeWavePropertyPath(ContainerPath, 0));
				Action->AddPropertyBinding(SoundsParameterName, ContainerPath);
				Error = CaptureError(*TestRunner, TEXT("SetContainerSound: the sound is bound to parameter 'SoundsParameter' (at 'Context.Sounds')"), [this, Collection]()
				{
					Subsystem->SetContainerSound(Collection, PlayEventName, 0, MakeWave());
				});
				ASSERT_THAT(IsFalse(Error.IsEmpty()));
				ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));
			}
		}

		TEST_METHOD(GetContainerSoundModesListsTheSelectorRulesOnly)
		{
			// Sound mode isn't a selector rule; SetContainerSound sets it.
			const TArray<UScriptStruct*> Modes = Subsystem->GetContainerSoundModes();
			ASSERT_THAT(IsTrue(Modes.Num() >= 2));
			ASSERT_THAT(IsFalse(Modes.Contains(FSoundContainerMode_Sound::StaticStruct())));
			ASSERT_THAT(IsTrue(Modes.Contains(FSoundContainerMode_Random::StaticStruct())));
			ASSERT_THAT(IsTrue(Modes.Contains(FSoundContainerMode_Shuffle::StaticStruct())));
			ASSERT_THAT(IsFalse(Modes.Contains(FSoundContainerMode_Selector::StaticStruct())));
		}

		TEST_METHOD(SetContainerSoundModeMatchesTheCardFromEachStart)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const TArray<const UScriptStruct*> ActionTypes = GetContainerActionTypes();
			ASSERT_THAT(AreEqual(2, ActionTypes.Num()));
			USoundWave* First = MakeWave();
			USoundWave* Second = MakeWave();
			for (const UScriptStruct* ActionType : ActionTypes)
			{
				for (const EStart Start : AllStarts)
				{
					for (UScriptStruct* Mode : Subsystem->GetContainerSoundModes())
					{
						const FString Case = FString::Printf(TEXT("%s from start %d to %s"), *ActionType->GetName(), static_cast<int32>(Start), *Mode->GetName());
						USubsonicEventCollection* CardCollection = MakeCollectionWithAction(ActionType);
						USubsonicEventCollection* ScriptCollection = MakeCollectionWithAction(ActionType);
						ASSERT_THAT(IsTrue(ApplyStart(*CardCollection, Start, First, Second)));
						ASSERT_THAT(IsTrue(ApplyStart(*ScriptCollection, Start, First, Second)));

						SSubsonicPlayActionCard::SetSoundMode(MakeContext(*CardCollection), *Mode);
						Subsystem->SetContainerSoundMode(ScriptCollection, PlayEventName, 0, Mode);

						ASSERT_THAT(IsTrue(DescribesSameAction(CardCollection, ScriptCollection, Case)));
						ASSERT_THAT(IsTrue(GetSoundMode(*ScriptCollection) == Mode));
					}
				}
			}
		}

		TEST_METHOD(SetContainerSoundModeKeepsAnEmptyEntryABindingNames)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			ASSERT_THAT(IsTrue(ApplyStart(*Collection, EStart::SoundEmptyWithBoundValue, nullptr, nullptr)));

			Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Random::StaticStruct());
			ASSERT_THAT(IsTrue(IsSelector(*Collection)));
			ASSERT_THAT(AreEqual(1, GetEntryCount(*Collection)));
			ASSERT_THAT(AreEqual(GainParameterName, GetBoundParameter(*Collection, MakeVolumePath(0))));

			// Without the binding the empty entry goes, as no play picks it.
			USubsonicEventCollection* Unbound = MakeCollectionWithPlay();
			ASSERT_THAT(IsTrue(ApplyStart(*Unbound, EStart::SoundEmpty, nullptr, nullptr)));
			Subsystem->SetContainerSoundMode(Unbound, PlayEventName, 0, FSoundContainerMode_Random::StaticStruct());
			ASSERT_THAT(AreEqual(0, GetEntryCount(*Unbound)));
		}

		TEST_METHOD(SetContainerSoundModeIsOneUndoableEdit)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			USoundWave* Wave = MakeWave();
			Subsystem->SetContainerSound(Collection, PlayEventName, 0, Wave);
			const int32 TransactionCount = GetTransactionCount();

			Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Shuffle::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Shuffle::StaticStruct()));
			ASSERT_THAT(AreEqual(1, GetEntryCount(*Collection)));

			// The mode it has already writes nothing.
			Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Shuffle::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Sound::StaticStruct()));
			ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 0) == Wave));

			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Shuffle::StaticStruct()));
		}

		TEST_METHOD(SetContainerSoundModeRefusesOtherModesAndActionsAndABoundSound)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());

			FString Error = CaptureError(*TestRunner, TEXT("'None' is not a sound mode"), [this, Collection]()
			{
				Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, nullptr);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("(see GetContainerSoundModes)"))));

			Error = CaptureError(*TestRunner, TEXT("'SoundContainerMode_Selector' is not a sound mode"), [this, Collection]()
			{
				Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Selector::StaticStruct());
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SoundContainerMode_Random"))));

			Error = CaptureError(*TestRunner, TEXT("plays no sounds of its own"), [this, Collection]()
			{
				Subsystem->SetContainerSoundMode(Collection, PlayEventName, 1, FSoundContainerMode_Random::StaticStruct());
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("action 1 of event 'Play' is a Stop Source"))));
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("use a Play Source or a Play Sound"))));

			Error = CaptureError(*TestRunner, TEXT("ActionIndex 2 is out of range"), [this, Collection]()
			{
				Subsystem->SetContainerSoundMode(Collection, PlayEventName, 2, FSoundContainerMode_Random::StaticStruct());
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("from 0 to 1"))));

			Core::FSubsonicEventActionBase* Action = FindMutableAction(*Collection);
			ASSERT_THAT(IsNotNull(Action));
			Action->AddPropertyBinding(WaveParameterName, PlayActionCardModel::GetSoundPropertyPath());
			const int32 TransactionCount = GetTransactionCount();
			Error = CaptureError(*TestRunner, TEXT("the sound is bound to parameter 'WaveParameter'"), [this, Collection]()
			{
				Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Random::StaticStruct());
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("remove the binding in the Event Collection Editor"))));
			ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Sound::StaticStruct()));

			// The card refuses the same switch.
			SSubsonicPlayActionCard::SetSoundMode(MakeContext(*Collection), *FSoundContainerMode_Random::StaticStruct());
			ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));
		}

		TEST_METHOD(SetContainerSoundModeRefusesSoundModeAndPointsToSetContainerSound)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			// SetContainerSoundMode refuses Sound mode, bound or not.
			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			ASSERT_THAT(IsTrue(ApplyStart(*Collection, EStart::RandomWithBoundWave, nullptr, MakeWave())));
			const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction(*Collection);
			ASSERT_THAT(IsTrue(Action.IsSet()));
			ASSERT_THAT(IsTrue(PlayActionCardModel::IsSoundBound(*Action)));
			const int32 TransactionCount = GetTransactionCount();

			const FString Error = CaptureError(*TestRunner, TEXT("SetContainerSoundMode: Sound mode is set by SetContainerSound"), [this, Collection]()
			{
				Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Sound::StaticStruct());
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("pass a selector rule of GetContainerSoundModes here"))));
			ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));
			ASSERT_THAT(IsTrue(IsSelector(*Collection)));

			// SetContainerSound sets Sound mode.
			USubsonicEventCollection* Unbound = MakeCollectionWithPlay();
			Subsystem->AddContainerSounds(Unbound, PlayEventName, 0, { MakeWave(), MakeWave() });
			ASSERT_THAT(IsTrue(IsSelector(*Unbound)));
			Subsystem->SetContainerSound(Unbound, PlayEventName, 0, MakeWave());
			ASSERT_THAT(IsTrue(GetSoundMode(*Unbound) == FSoundContainerMode_Sound::StaticStruct()));

			// Another rule still switches.
			Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Shuffle::StaticStruct());
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Shuffle::StaticStruct()));
		}

		TEST_METHOD(SoundEditsRefuseAWholeContainerABindingSupplies)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const TArray<const UScriptStruct*> ActionTypes = GetContainerActionTypes();
			ASSERT_THAT(AreEqual(2, ActionTypes.Num()));
			for (const UScriptStruct* ActionType : ActionTypes)
			{
				USubsonicEventCollection* Collection = MakeCollectionWithAction(ActionType);
				ASSERT_THAT(IsTrue(ApplyStart(*Collection, EStart::RandomWithWaves, MakeWave(), MakeWave())));
				Core::FSubsonicEventActionBase* Action = FindMutableAction(*Collection);
				ASSERT_THAT(IsNotNull(Action));
				Action->AddPropertyBinding(SoundsParameterName, ContainerPath);
				const int32 TransactionCount = GetTransactionCount();

				// The card takes none of these edits either.
				const FActionEventViewContext Context = MakeContext(*Collection);
				SSubsonicPlayActionCard::AddWaves(Context, { MakeWave() });
				SSubsonicPlayActionCard::RemoveWave(Context, 0);
				SSubsonicPlayActionCard::SetSoundMode(Context, *FSoundContainerMode_Shuffle::StaticStruct());
				ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));

				TestRunner->AddExpectedMessagePlain(TEXT("the sounds are bound to parameter 'SoundsParameter' (at 'Context.Sounds')"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3);
				FString Error = CaptureRaisedError([this, Collection]() { Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MakeWave() }); });
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("AddContainerSounds"))));
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("change the parameter's value instead"))));
				Error = CaptureRaisedError([this, Collection]() { Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 0); });
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("RemoveContainerSound"))));
				Error = CaptureRaisedError([this, Collection]() { Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Shuffle::StaticStruct()); });
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSoundMode"))));

				ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));
				ASSERT_THAT(AreEqual(2, GetEntryCount(*Collection)));
				ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Random::StaticStruct()));
			}
		}

		TEST_METHOD(AddContainerSoundsMatchesTheCardFromEachStart)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const TArray<const UScriptStruct*> ActionTypes = GetContainerActionTypes();
			ASSERT_THAT(AreEqual(2, ActionTypes.Num()));
			USoundWave* First = MakeWave();
			USoundWave* Second = MakeWave();
			USoundWave* Third = MakeWave();
			const TArray<USoundWave*> Added = { Second, Third, Third };
			for (const UScriptStruct* ActionType : ActionTypes)
			{
				for (const EStart Start : AllStarts)
				{
					const FString Case = FString::Printf(TEXT("%s from start %d"), *ActionType->GetName(), static_cast<int32>(Start));
					USubsonicEventCollection* CardCollection = MakeCollectionWithAction(ActionType);
					USubsonicEventCollection* ScriptCollection = MakeCollectionWithAction(ActionType);
					ASSERT_THAT(IsTrue(ApplyStart(*CardCollection, Start, First, Second)));
					ASSERT_THAT(IsTrue(ApplyStart(*ScriptCollection, Start, First, Second)));

					SSubsonicPlayActionCard::AddWaves(MakeContext(*CardCollection), Added);
					Subsystem->AddContainerSounds(ScriptCollection, PlayEventName, 0, Added);

					ASSERT_THAT(IsTrue(DescribesSameAction(CardCollection, ScriptCollection, Case)));
					ASSERT_THAT(IsTrue(IsSelector(*ScriptCollection)));
				}
			}
		}

		TEST_METHOD(AddContainerSoundsLeavesAnEntryWhoseWaveABindingSupplies)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			// Entry 0 is empty, its wave bound; the new wave goes after the selector's waves rather than into it.
			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			USoundWave* Second = MakeWave();
			USoundWave* Added = MakeWave();
			ASSERT_THAT(IsTrue(ApplyStart(*Collection, EStart::RandomWithBoundWave, nullptr, Second)));
			const FName FirstWavePath = SoundContainer::MakeWavePropertyPath(ContainerPath, 0);

			Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { Added });
			ASSERT_THAT(AreEqual(3, GetEntryCount(*Collection)));
			ASSERT_THAT(IsNull(GetEntryWave(*Collection, 0)));
			ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 2) == Added));
			ASSERT_THAT(AreEqual(WaveParameterName, GetBoundParameter(*Collection, FirstWavePath)));
		}

		TEST_METHOD(AddContainerSoundsAddsSelectorWavesInOneUndoableEdit)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			USoundWave* First = MakeWave();
			USoundWave* Second = MakeWave();
			const int32 TransactionCount = GetTransactionCount();

			// The new action's Sound mode holds an empty entry, which the first wave fills.
			Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { First, Second });
			ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Random::StaticStruct()));
			ASSERT_THAT(AreEqual(2, GetEntryCount(*Collection)));
			ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 0) == First));
			ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 1) == Second));

			// Waves a selector holds already write nothing.
			Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { Second });
			ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Sound::StaticStruct()));
			ASSERT_THAT(IsNull(GetEntryWave(*Collection, 0)));

			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(AreEqual(2, GetEntryCount(*Collection)));
			ASSERT_THAT(IsTrue(GetEntryWave(*Collection, 1) == Second));
		}

		TEST_METHOD(AddContainerSoundsRefusesWhatTheSelectorRefuses)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MakeWave() });
			const int32 TransactionCount = GetTransactionCount();

			FString Error = CaptureError(*TestRunner, TEXT("Sounds must hold at least one Sound Wave"), [this, Collection]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("call SetContainerSound with None"))));

			Error = CaptureError(*TestRunner, TEXT("Sounds[1] is None"), [this, Collection]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MakeWave(), nullptr });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("pass only Sound Waves"))));

			// A MetaSound plays only in Sound mode. Not initialized: an empty transient MetaSound fails to register.
			UMetaSoundSource* MetaSound = NewObject<UMetaSoundSource>(GetTransientPackage());
			Error = CaptureError(*TestRunner, TEXT("a selector takes only Sound Waves; call SetContainerSound"), [this, Collection, MetaSound]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MetaSound });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("MetaSoundSource"))));

			USoundWaveProcedural* ProceduralSound = NewObject<USoundWaveProcedural>(GetTransientPackage());
			Error = CaptureError(*TestRunner, TEXT("a selector takes only Sound Waves; it can't be played"), [this, Collection, ProceduralSound]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { ProceduralSound });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SoundWaveProcedural"))));

			Error = CaptureError(*TestRunner, TEXT("plays no sounds of its own"), [this, Collection]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 1, { MakeWave() });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("action 1 of event 'Play' is a Stop Source"))));

			Error = CaptureError(*TestRunner, TEXT("ActionIndex 2 is out of range"), [this, Collection]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 2, { MakeWave() });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("from 0 to 1"))));

			ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));
			ASSERT_THAT(AreEqual(1, GetEntryCount(*Collection)));
		}

		TEST_METHOD(AddContainerSoundsRefusesABoundSoundAndAnUnreadableWave)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			Core::FSubsonicEventActionBase* Action = FindMutableAction(*Collection);
			ASSERT_THAT(IsNotNull(Action));
			Action->AddPropertyBinding(WaveParameterName, PlayActionCardModel::GetSoundPropertyPath());
			const int32 TransactionCount = GetTransactionCount();

			FString Error = CaptureError(*TestRunner, TEXT("the sound is bound to parameter 'WaveParameter'"), [this, Collection]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MakeWave() });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("which a selector would hide"))));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Sound::StaticStruct()));

			// The card refuses the same drop.
			SSubsonicPlayActionCard::AddWaves(MakeContext(*Collection), { MakeWave() });
			ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));

			// An asset in a folder the user can't see, which the read check refuses by its package path.
			const FString PackageName = FString::Printf(TEXT("%s/W_Hidden_%s"), HiddenFolder, *FGuid::NewGuid().ToString(EGuidFormats::Short));
			UPackage* Package = CreatePackage(*PackageName);
			USoundWave* HiddenWave = NewObject<USoundWave>(Package, *FPackageName::GetShortName(PackageName), RF_Public | RF_Standalone);
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			AssetTools.GetFolderPermissionList()->AddDenyListItem(PermissionOwner, HiddenFolder);
			ON_SCOPE_EXIT
			{
				AssetTools.GetFolderPermissionList()->UnregisterOwner(PermissionOwner);
				HiddenWave->ClearFlags(RF_Public | RF_Standalone);
				HiddenWave->MarkAsGarbage();
			};

			USubsonicEventCollection* OtherCollection = MakeCollectionWithPlay();
			// Both functions refuse the hidden wave with the same text, so one expectation claims both lines.
			TestRunner->AddExpectedMessagePlain(TEXT("is not accessible"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
			Error = CaptureRaisedError([this, OtherCollection, HiddenWave]()
			{
				Subsystem->AddContainerSounds(OtherCollection, PlayEventName, 0, { MakeWave(), HiddenWave });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("W_Hidden_"))));
			Error = CaptureRaisedError([this, OtherCollection, HiddenWave]()
			{
				Subsystem->SetContainerSound(OtherCollection, PlayEventName, 0, HiddenWave);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSound: "))));
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("is not accessible"))));
			ASSERT_THAT(IsNull(GetEntryWave(*OtherCollection, 0)));
			ASSERT_THAT(IsTrue(GetSoundMode(*OtherCollection) == FSoundContainerMode_Sound::StaticStruct()));
		}

		TEST_METHOD(RemoveContainerSoundMatchesTheCardAndMovesLaterBindings)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const TArray<const UScriptStruct*> ActionTypes = GetContainerActionTypes();
			ASSERT_THAT(AreEqual(2, ActionTypes.Num()));
			const TArray<USoundWave*> Waves = { MakeWave(), MakeWave(), MakeWave() };
			for (const UScriptStruct* ActionType : ActionTypes)
			{
				USubsonicEventCollection* Collections[2] = { MakeCollectionWithAction(ActionType), MakeCollectionWithAction(ActionType) };
				for (USubsonicEventCollection* Collection : Collections)
				{
					Subsystem->AddContainerSounds(Collection, PlayEventName, 0, Waves);
					Core::FSubsonicEventActionBase* Action = FindMutableAction(*Collection);
					ASSERT_THAT(IsNotNull(Action));
					Action->AddPropertyBinding(GainParameterName, MakeVolumePath(2));
				}
				const int32 TransactionCount = GetTransactionCount();

				SSubsonicPlayActionCard::RemoveWave(MakeContext(*Collections[0]), 0);
				Subsystem->RemoveContainerSound(Collections[1], PlayEventName, 0, 0);
				ASSERT_THAT(IsTrue(DescribesSameAction(Collections[0], Collections[1], ActionType->GetName())));
				ASSERT_THAT(AreEqual(TransactionCount + 2, GetTransactionCount()));

				ASSERT_THAT(AreEqual(2, GetEntryCount(*Collections[1])));
				ASSERT_THAT(IsTrue(GetEntryWave(*Collections[1], 0) == Waves[1]));
				const FSubsonicActionDescription Description = DescribeAction(Collections[1]);
				const FName* BoundParameter = Description.Bindings.Find(MakeVolumePath(1));
				ASSERT_THAT(IsNotNull(BoundParameter));
				ASSERT_THAT(AreEqual(GainParameterName, *BoundParameter));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				ASSERT_THAT(AreEqual(3, GetEntryCount(*Collections[1])));
				ASSERT_THAT(IsTrue(GetEntryWave(*Collections[1], 0) == Waves[0]));
				ASSERT_THAT(AreEqual(GainParameterName, GetBoundParameter(*Collections[1], MakeVolumePath(2))));

				ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
				ASSERT_THAT(AreEqual(2, GetEntryCount(*Collections[1])));
				ASSERT_THAT(AreEqual(GainParameterName, GetBoundParameter(*Collections[1], MakeVolumePath(1))));
			}
		}

		TEST_METHOD(RemoveContainerSoundTakesABoundWavesBindingWithIt)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			// Removing bound entry 0, as the card's Remove does, drops its binding and moves entry 1's level binding. The level
			// starts at Gain's default, as the editor's rebind after an edit would set it.
			USoundWave* Second = MakeWave();
			USubsonicEventCollection* Collections[2] = { MakeCollectionWithPlay(), MakeCollectionWithPlay() };
			for (USubsonicEventCollection* Collection : Collections)
			{
				ASSERT_THAT(IsTrue(ApplyStart(*Collection, EStart::RandomWithBoundWave, nullptr, Second)));
				Core::FSubsonicEventActionBase* Action = FindMutableAction(*Collection);
				FSoundContainer* Sounds = FindMutableSounds(*Collection);
				ASSERT_THAT(IsNotNull(Action));
				ASSERT_THAT(IsNotNull(Sounds));
				Action->AddPropertyBinding(GainParameterName, MakeVolumePath(1));
				PlayActionCardModel::WriteKnobValue(*Sounds, { .Knob = PlayActionCardModel::EKnob::Volume, .EntryIndex = 1 }, 0.0f);
			}

			SSubsonicPlayActionCard::RemoveWave(MakeContext(*Collections[0]), 0);
			Subsystem->RemoveContainerSound(Collections[1], PlayEventName, 0, 0);
			ASSERT_THAT(IsTrue(DescribesSameAction(Collections[0], Collections[1], TEXT("bound wave"))));

			const FName FirstWavePath = SoundContainer::MakeWavePropertyPath(ContainerPath, 0);
			ASSERT_THAT(AreEqual(1, GetEntryCount(*Collections[1])));
			ASSERT_THAT(IsTrue(GetEntryWave(*Collections[1], 0) == Second));
			ASSERT_THAT(IsTrue(GetBoundParameter(*Collections[1], FirstWavePath).IsNone()));
			ASSERT_THAT(AreEqual(GainParameterName, GetBoundParameter(*Collections[1], MakeVolumePath(0))));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(2, GetEntryCount(*Collections[1])));
			ASSERT_THAT(AreEqual(WaveParameterName, GetBoundParameter(*Collections[1], FirstWavePath)));
		}

		TEST_METHOD(RemovingTheLastWaveLeavesAnEmptySelectorAsTheCardDoes)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USoundWave* Wave = MakeWave();
			USubsonicEventCollection* CardCollection = MakeCollectionWithPlay();
			USubsonicEventCollection* ScriptCollection = MakeCollectionWithPlay();
			Subsystem->AddContainerSounds(CardCollection, PlayEventName, 0, { Wave });
			Subsystem->AddContainerSounds(ScriptCollection, PlayEventName, 0, { Wave });

			SSubsonicPlayActionCard::RemoveWave(MakeContext(*CardCollection), 0);
			Subsystem->RemoveContainerSound(ScriptCollection, PlayEventName, 0, 0);
			ASSERT_THAT(IsTrue(DescribesSameAction(CardCollection, ScriptCollection, TEXT("last wave"))));

			const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction(*ScriptCollection);
			ASSERT_THAT(IsTrue(Action.IsSet()));
			ASSERT_THAT(IsTrue(Action->Sounds.IsMode<FSoundContainerMode_Random>()));
			ASSERT_THAT(IsTrue(Action->Sounds.SoundData.IsEmpty()));
			ASSERT_THAT(IsTrue(PlayActionCardModel::HasCard(*Action)));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(1, GetEntryCount(*ScriptCollection)));
		}

		TEST_METHOD(RemoveContainerSoundRefusesSoundModeOtherActionsAndBadIndices)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithPlay();
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->SetContainerSound(Collection, PlayEventName, 0, MakeWave());

			FString Error = CaptureError(*TestRunner, TEXT("is in Sound mode"), [this, Collection]()
			{
				Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("call SetContainerSound with None"))));

			Error = CaptureError(*TestRunner, TEXT("plays no sounds of its own"), [this, Collection]()
			{
				Subsystem->RemoveContainerSound(Collection, PlayEventName, 1, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("action 1 of event 'Play' is a Stop Source"))));

			Error = CaptureError(*TestRunner, TEXT("ActionIndex 2 is out of range"), [this, Collection]()
			{
				Subsystem->RemoveContainerSound(Collection, PlayEventName, 2, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("from 0 to 1"))));

			Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MakeWave() });
			Error = CaptureError(*TestRunner, TEXT("SoundIndex 2 is out of range for action 0"), [this, Collection]()
			{
				Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 2);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("it must be from 0 to 1"))));

			Error = CaptureError(*TestRunner, TEXT("SoundIndex -1 is out of range for action 0"), [this, Collection]()
			{
				Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, -1);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("it must be from 0 to 1"))));

			Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 1);
			Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 0);
			Error = CaptureError(*TestRunner, TEXT("has no sounds"), [this, Collection]()
			{
				Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SoundIndex 0 is out of range; action 0 of event 'Play'"))));
		}

		TEST_METHOD(GetInstancedMixReturnsTheMixTheActionOwns)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			FControlBusMixActionEventViewCustomization::SetInstanced(MakeContext(*Collection), true);

			const Core::FSubsonicEventActionDefinition* Definition = Collection->GetDefinition().FindAction(MakeActionHandle(*Collection));
			ASSERT_THAT(IsNotNull(Definition));
			const FSubsonicEventAction_ControlBusMixActivate* Activate = Definition->GetAction().GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
			ASSERT_THAT(IsNotNull(Activate));
			ASSERT_THAT(IsTrue(Activate->IsInstanced()));

			USoundControlBusMix* Mix = Subsystem->GetInstancedMix(Collection, PlayEventName, 0);
			ASSERT_THAT(IsNotNull(Mix));
			ASSERT_THAT(IsTrue(Mix == Activate->GetMix()));
			ASSERT_THAT(IsTrue(Mix->GetOuter() == Collection));
		}

		TEST_METHOD(GetInstancedMixRefusesAnAssetMixAndOtherActions)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_ControlBusMixDeactivate::StaticStruct());

			FString Error = CaptureError(*TestRunner, TEXT("uses a mix asset ('None')"), [this, Collection]()
			{
				Subsystem->GetInstancedMix(Collection, PlayEventName, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("call SetMixInstanced first"))));

			Error = CaptureError(*TestRunner, TEXT("not an Activate Mix"), [this, Collection]()
			{
				Subsystem->GetInstancedMix(Collection, PlayEventName, 1);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("action 1 of event 'Play' is a Deactivate Mix"))));

			Error = CaptureError(*TestRunner, TEXT("ActionIndex 2 is out of range"), [this, Collection]()
			{
				Subsystem->GetInstancedMix(Collection, PlayEventName, 2);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("from 0 to 1"))));

			// An instanced source with no mix, which only a broken asset has.
			Core::FSubsonicEventActionDefinition* Definition = FindMutableActionDefinition(*Collection);
			ASSERT_THAT(IsNotNull(Definition));
			FSubsonicEventAction_ControlBusMixActivate* Activate = static_cast<FSubsonicEventAction_ControlBusMixActivate*>(Definition->GetMutableActionBase());
			ASSERT_THAT(IsNotNull(Activate));
			Activate->MixSource.InitializeAsScriptStruct(FControlBusMixSource_Instanced::StaticStruct());
			Error = CaptureError(*TestRunner, TEXT("has no instanced mix yet"), [this, Collection]()
			{
				Subsystem->GetInstancedMix(Collection, PlayEventName, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("action 0 of event 'Play'"))));

			// The error's advice works: SetAction with the action's own copy gives it a mix.
			Subsystem->SetAction(Collection, PlayEventName, 0, Subsystem->GetAction(Collection, PlayEventName, 0));
			ASSERT_THAT(IsNotNull(Subsystem->GetInstancedMix(Collection, PlayEventName, 0)));
		}

		TEST_METHOD(SoundAndMixFunctionsRefuseMissingInheritedAndUnloadedActionsAndNoCollection)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Parent = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			USubsonicEventCollection* Child = MakeCollection();
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			// Every function reads only local events; the same inherited-event error comes from each.
			TestRunner->AddExpectedMessagePlain(TEXT("call OverrideInheritedEvent to edit it"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 5);
			FString Error = CaptureRaisedError([this, Child]() { Subsystem->GetInstancedMix(Child, PlayEventName, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("is inherited from"))));
			Error = CaptureRaisedError([this, Child]() { Subsystem->AddContainerSounds(Child, PlayEventName, 0, { MakeWave() }); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("is inherited from"))));
			Error = CaptureRaisedError([this, Child]() { Subsystem->RemoveContainerSound(Child, PlayEventName, 0, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("is inherited from"))));
			Error = CaptureRaisedError([this, Child]() { Subsystem->SetContainerSoundMode(Child, PlayEventName, 0, FSoundContainerMode_Random::StaticStruct()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("is inherited from"))));
			Error = CaptureRaisedError([this, Child]() { Subsystem->SetContainerSound(Child, PlayEventName, 0, MakeWave()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("is inherited from"))));

			TestRunner->AddExpectedMessagePlain(TEXT("has no event 'Missing'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 5);
			Error = CaptureRaisedError([this, Parent]() { Subsystem->GetInstancedMix(Parent, "Missing", 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("(see DescribeEventCollection)"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->AddContainerSounds(Parent, "Missing", 0, { MakeWave() }); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("(see DescribeEventCollection)"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->RemoveContainerSound(Parent, "Missing", 0, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("(see DescribeEventCollection)"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->SetContainerSoundMode(Parent, "Missing", 0, FSoundContainerMode_Random::StaticStruct()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("(see DescribeEventCollection)"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->SetContainerSound(Parent, "Missing", 0, MakeWave()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("(see DescribeEventCollection)"))));

			// An action whose type no longer exists has no type to edit.
			Core::FSubsonicEventActionDefinition* Definition = FindMutableActionDefinition(*Parent);
			ASSERT_THAT(IsNotNull(Definition));
			Definition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>());
			TestRunner->AddExpectedMessagePlain(TEXT("failed to load, as its type no longer exists"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 5);
			Error = CaptureRaisedError([this, Parent]() { Subsystem->GetInstancedMix(Parent, PlayEventName, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("GetInstancedMix"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->AddContainerSounds(Parent, PlayEventName, 0, { MakeWave() }); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("AddContainerSounds"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->RemoveContainerSound(Parent, PlayEventName, 0, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("RemoveContainerSound"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->SetContainerSoundMode(Parent, PlayEventName, 0, FSoundContainerMode_Random::StaticStruct()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSoundMode"))));
			Error = CaptureRaisedError([this, Parent]() { Subsystem->SetContainerSound(Parent, PlayEventName, 0, MakeWave()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSound"))));

			TestRunner->AddExpectedMessagePlain(TEXT("Collection must not be null"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 5);
			Error = CaptureRaisedError([this]() { Subsystem->GetInstancedMix(nullptr, PlayEventName, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("GetInstancedMix"))));
			Error = CaptureRaisedError([this]() { Subsystem->AddContainerSounds(nullptr, PlayEventName, 0, { MakeWave() }); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("AddContainerSounds"))));
			Error = CaptureRaisedError([this]() { Subsystem->RemoveContainerSound(nullptr, PlayEventName, 0, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("RemoveContainerSound"))));
			Error = CaptureRaisedError([this]() { Subsystem->SetContainerSoundMode(nullptr, PlayEventName, 0, FSoundContainerMode_Random::StaticStruct()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSoundMode"))));
			Error = CaptureRaisedError([this]() { Subsystem->SetContainerSound(nullptr, PlayEventName, 0, MakeWave()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSound"))));
		}

		TEST_METHOD(SoundAndMixFunctionsRefuseAReadOnlyCollection)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const FString AssetName = FString::Printf(TEXT("SSC_Test_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			USubsonicEventCollection* Collection = Subsystem->CreateEventCollection(ReadOnlyFolder, AssetName);
			ASSERT_THAT(IsNotNull(Collection));
			Subsystem->AddEvent(Collection, PlayEventName);
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());

			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(PermissionOwner, ReadOnlyFolder);
			ON_SCOPE_EXIT
			{
				AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
				ObjectTools::DeleteObjectsUnchecked({ Collection });
			};

			TestRunner->AddExpectedMessagePlain(TEXT("is read-only"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 5);
			FString Error = CaptureRaisedError([this, Collection]() { Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MakeWave() }); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("AddContainerSounds"))));
			Error = CaptureRaisedError([this, Collection]() { Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("RemoveContainerSound"))));
			Error = CaptureRaisedError([this, Collection]() { Subsystem->SetContainerSoundMode(Collection, PlayEventName, 0, FSoundContainerMode_Random::StaticStruct()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSoundMode"))));
			Error = CaptureRaisedError([this, Collection]() { Subsystem->SetContainerSound(Collection, PlayEventName, 0, MakeWave()); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetContainerSound"))));
			Error = CaptureRaisedError([this, Collection]() { Subsystem->GetInstancedMix(Collection, PlayEventName, 0); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("GetInstancedMix"))));
			ASSERT_THAT(IsTrue(GetSoundMode(*Collection) == FSoundContainerMode_Sound::StaticStruct()));
		}

		TEST_METHOD(PlaySoundErrorsUseContainerWording)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			UScriptStruct* PlaySoundStruct = FindPlaySoundStruct();
			ASSERT_THAT(IsNotNull(PlaySoundStruct));
			USubsonicEventCollection* Collection = MakeCollectionWithAction(PlaySoundStruct);

			FString Error = CaptureError(*TestRunner, TEXT("is in Sound mode, which keeps its one entry"), [this, Collection]()
			{
				Subsystem->RemoveContainerSound(Collection, PlayEventName, 0, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("which keeps its one entry; call SetContainerSound with None"))));

			Error = CaptureError(*TestRunner, TEXT("Sounds must hold at least one Sound Wave"), [this, Collection]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("to remove a wave, call RemoveContainerSound"))));

			UMetaSoundSource* MetaSound = NewObject<UMetaSoundSource>(GetTransientPackage());
			Error = CaptureError(*TestRunner, TEXT("a selector takes only Sound Waves"), [this, Collection, MetaSound]()
			{
				Subsystem->AddContainerSounds(Collection, PlayEventName, 0, { MetaSound });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("call SetContainerSound to play it in Sound mode"))));
		}

		TEST_METHOD(StageEditsThroughTheInstancedMixShowInDescribeAndUndo)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			FControlBusMixActionEventViewCustomization::SetInstanced(MakeContext(*Collection), true);
			USoundControlBusMix* Mix = Subsystem->GetInstancedMix(Collection, PlayEventName, 0);
			ASSERT_THAT(IsNotNull(Mix));
			ASSERT_THAT(IsTrue(Mix->HasAnyFlags(RF_Transactional)));

			const FName StagesName = GET_MEMBER_NAME_CHECKED(USoundControlBusMix, MixStages);
			FSubsonicActionDescription Description = DescribeAction(Collection);
			const FString* InitialStages = Description.InstancedMixProperties.Find(StagesName);
			ASSERT_THAT(IsNotNull(InitialStages));
			const FString StagesBefore = *InitialStages;

			// As a script's set_editor_property inside a ScopedEditorTransaction does: the property write calls Modify on the mix.
			USoundControlBus* Bus = NewObject<USoundControlBus>(GetTransientPackage());
			TArray<FSoundControlBusMixStage> Stages = { FSoundControlBusMixStage(Bus, 0.25f) };
			FProperty* StagesProperty = USoundControlBusMix::StaticClass()->FindPropertyByName(StagesName);
			ASSERT_THAT(IsNotNull(StagesProperty));
			{
				const FScopedTransaction Transaction(INVTEXT("Set Mix Stages"));
				const EPropertyAccessResultFlags Result = PropertyAccessUtil::SetPropertyValue_Object(StagesProperty, Mix, StagesProperty, &Stages, INDEX_NONE,
					PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);
				ASSERT_THAT(IsTrue(Result == EPropertyAccessResultFlags::Success));
			}
			ASSERT_THAT(AreEqual(1, Mix->MixStages.Num()));

			Description = DescribeAction(Collection);
			const FString* EditedStages = Description.InstancedMixProperties.Find(StagesName);
			ASSERT_THAT(IsNotNull(EditedStages));
			ASSERT_THAT(IsTrue(EditedStages->Contains(Bus->GetName())));
			ASSERT_THAT(IsTrue(EditedStages->Contains(TEXT("TargetValue=0.25"))));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(Mix->MixStages.IsEmpty()));
			Description = DescribeAction(Collection);
			const FString* UndoneStages = Description.InstancedMixProperties.Find(StagesName);
			ASSERT_THAT(IsNotNull(UndoneStages));
			ASSERT_THAT(AreEqual(StagesBefore, *UndoneStages));

			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(AreEqual(1, Mix->MixStages.Num()));
		}

		TEST_METHOD(DescribeLeavesInstancedMixPropertiesEmptyForOtherActions)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			const FSubsonicEventCollectionDescription Description = Subsystem->DescribeEventCollection(Collection);
			const FSubsonicActionDescription* MixAction = FindActionDescription(Description, 0);
			const FSubsonicActionDescription* PlayAction = FindActionDescription(Description, 1);
			ASSERT_THAT(IsNotNull(MixAction));
			ASSERT_THAT(IsNotNull(PlayAction));
			ASSERT_THAT(IsTrue(MixAction->InstancedMixProperties.IsEmpty()));
			ASSERT_THAT(IsTrue(PlayAction->InstancedMixProperties.IsEmpty()));
		}

		TEST_METHOD(SetMixInstancedMatchesTheCardsSourceSwitchAndUndoes)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USoundControlBusMix* Asset = NewObject<USoundControlBusMix>(GetTransientPackage());
			Asset->Duration = 4.0;
			USubsonicEventCollection* Scripted = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			USubsonicEventCollection* Carded = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			FControlBusMixActionEventViewCustomization::SetMix(MakeContext(*Scripted), Asset);
			FControlBusMixActionEventViewCustomization::SetMix(MakeContext(*Carded), Asset);
			const int32 TransactionCount = GetTransactionCount();

			Subsystem->SetMixInstanced(Scripted, PlayEventName, 0, true);
			ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));
			FControlBusMixActionEventViewCustomization::SetInstanced(MakeContext(*Carded), true);

			// The new instanced mix starts as a copy of the asset, as on the card.
			USoundControlBusMix* ScriptedMix = Subsystem->GetInstancedMix(Scripted, PlayEventName, 0);
			USoundControlBusMix* CardedMix = Subsystem->GetInstancedMix(Carded, PlayEventName, 0);
			ASSERT_THAT(IsNotNull(ScriptedMix));
			ASSERT_THAT(IsNotNull(CardedMix));
			ASSERT_THAT(IsTrue(ScriptedMix != Asset));
			ASSERT_THAT(IsTrue(ScriptedMix->Duration == CardedMix->Duration));
			ASSERT_THAT(IsTrue(ScriptedMix->Duration == 4.0));

			// The same source again writes nothing.
			Subsystem->SetMixInstanced(Scripted, PlayEventName, 0, true);
			ASSERT_THAT(AreEqual(TransactionCount + 2, GetTransactionCount()));

			// The card's edit is on the buffer after the script's.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const FSubsonicEventAction_ControlBusMixActivate* Undone = FindCardActionDefinitionAs<FSubsonicEventAction_ControlBusMixActivate>(*Scripted);
			ASSERT_THAT(IsNotNull(Undone));
			ASSERT_THAT(IsFalse(Undone->IsInstanced()));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			const FSubsonicEventAction_ControlBusMixActivate* Redone = FindCardActionDefinitionAs<FSubsonicEventAction_ControlBusMixActivate>(*Scripted);
			ASSERT_THAT(IsNotNull(Redone));
			ASSERT_THAT(IsTrue(Redone->IsInstanced()));

			// Back to an asset mix, which leaves no instanced mix to get.
			Subsystem->SetMixInstanced(Scripted, PlayEventName, 0, false);
			const FString Error = CaptureError(*TestRunner, TEXT("GetInstancedMix: action 0 of event 'Play' uses a mix asset"), [this, Scripted]()
			{
				Subsystem->GetInstancedMix(Scripted, PlayEventName, 0);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("call SetMixInstanced first"))));
		}

		TEST_METHOD(SetMixInstancedOnADeactivateTakesTheOnlyInstancedMixName)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			Subsystem->SetMixInstanced(Collection, PlayEventName, 0, true);
			Subsystem->SetActionAudioHandle(Collection, PlayEventName, 0, TEXT("DuckMix"));
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_ControlBusMixDeactivate::StaticStruct());
			Subsystem->SetMixInstanced(Collection, PlayEventName, 1, true);

			const FSubsonicEventAction_ControlBusMixActivate* Activate = FindCardActionDefinitionAs<FSubsonicEventAction_ControlBusMixActivate>(*Collection, 0);
			const FSubsonicEventAction_ControlBusMixDeactivate* Deactivate = FindCardActionDefinitionAs<FSubsonicEventAction_ControlBusMixDeactivate>(*Collection, 1);
			ASSERT_THAT(IsNotNull(Activate));
			ASSERT_THAT(IsNotNull(Deactivate));
			ASSERT_THAT(IsTrue(Deactivate->IsInstanced()));
			ASSERT_THAT(AreEqual(FName("DuckMix"), Activate->GetMixHandleName()));
			ASSERT_THAT(AreEqual(Activate->GetMixHandleName(), Deactivate->GetMixHandleName()));

			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			const FString Error = CaptureError(*TestRunner, TEXT("SetMixInstanced: action 2 of event 'Play' is a Stop Source"), [this, Collection]()
			{
				Subsystem->SetMixInstanced(Collection, PlayEventName, 2, true);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("not an Activate Mix or a Deactivate Mix"))));

			const FString NullError = CaptureError(*TestRunner, TEXT("SetMixInstanced: Collection must not be null"), [this]()
			{
				Subsystem->SetMixInstanced(nullptr, PlayEventName, 0, true);
			});
			ASSERT_THAT(IsFalse(NullError.IsEmpty()));
		}

		TEST_METHOD(CopyInstancedMixFromAssetMatchesTheCardAndUndoes)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USoundControlBusMix* Asset = NewObject<USoundControlBusMix>(GetTransientPackage());
			Asset->Duration = 2.5;
			Asset->bRetriggerOnActivation = true;
			USubsonicEventCollection* Collection = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			Subsystem->SetMixInstanced(Collection, PlayEventName, 0, true);
			USoundControlBusMix* InstancedMix = Subsystem->GetInstancedMix(Collection, PlayEventName, 0);
			ASSERT_THAT(IsNotNull(InstancedMix));
			const double OriginalDuration = InstancedMix->Duration;
			const int32 TransactionCount = GetTransactionCount();

			Subsystem->CopyInstancedMixFromAsset(Collection, PlayEventName, 0, Asset);
			ASSERT_THAT(AreEqual(TransactionCount + 1, GetTransactionCount()));
			ASSERT_THAT(IsTrue(InstancedMix->Duration == 2.5));
			ASSERT_THAT(IsTrue(InstancedMix->bRetriggerOnActivation));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(InstancedMix->Duration == OriginalDuration));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(InstancedMix->Duration == 2.5));

			// The card's copy, from its model, ends the same.
			USubsonicEventCollection* Carded = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			Subsystem->SetMixInstanced(Carded, PlayEventName, 0, true);
			USoundControlBusMix* CardedMix = Subsystem->GetInstancedMix(Carded, PlayEventName, 0);
			ASSERT_THAT(IsNotNull(CardedMix));
			ASSERT_THAT(IsTrue(ControlBusMixCardModel::CopyFromAsset(*CardedMix, *Asset)));
			ASSERT_THAT(IsTrue(CardedMix->Duration == InstancedMix->Duration));
			ASSERT_THAT(IsTrue(CardedMix->bRetriggerOnActivation == InstancedMix->bRetriggerOnActivation));

			FString Error = CaptureError(*TestRunner, TEXT("CopyInstancedMixFromAsset: Asset must not be null"), [this, Collection]()
			{
				Subsystem->CopyInstancedMixFromAsset(Collection, PlayEventName, 0, nullptr);
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));
			Error = CaptureError(*TestRunner, TEXT("is an instanced mix, not a mix asset"), [this, Collection, CardedMix]()
			{
				Subsystem->CopyInstancedMixFromAsset(Collection, PlayEventName, 0, CardedMix);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("CopyInstancedMixFromAsset"))));
			Subsystem->SetMixInstanced(Collection, PlayEventName, 0, false);
			Error = CaptureError(*TestRunner, TEXT("CopyInstancedMixFromAsset: action 0 of event 'Play' uses a mix asset"), [this, Collection, Asset]()
			{
				Subsystem->CopyInstancedMixFromAsset(Collection, PlayEventName, 0, Asset);
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));
		}

		TEST_METHOD(SaveInstancedMixAsAssetCreatesAnUnlinkedAssetAndRefusesTakenAndReadOnlyPaths)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			const FString Folder = TEXT("/Game/SubsonicEventCollectionEditorSubsystemSoundTest_Mixes");
			const FString AssetName = FString::Printf(TEXT("CBM_Test_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			USoundControlBusMix* Saved = nullptr;
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			ON_SCOPE_EXIT
			{
				AssetTools.GetWritableFolderPermissionList()->UnregisterOwner("SubsonicSoundTestMixes");
				if (Saved)
				{
					ObjectTools::DeleteObjectsUnchecked({ Saved });
				}
			};

			USubsonicEventCollection* Collection = MakeCollectionWithAction(FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			Subsystem->SetMixInstanced(Collection, PlayEventName, 0, true);
			USoundControlBusMix* InstancedMix = Subsystem->GetInstancedMix(Collection, PlayEventName, 0);
			ASSERT_THAT(IsNotNull(InstancedMix));
			InstancedMix->Duration = 3.0;
			const int32 TransactionCount = GetTransactionCount();

			Saved = Subsystem->SaveInstancedMixAsAsset(Collection, PlayEventName, 0, Folder, AssetName);
			ASSERT_THAT(IsNotNull(Saved));
			ASSERT_THAT(AreEqual(Folder / AssetName, Saved->GetPackage()->GetName()));
			ASSERT_THAT(IsTrue(Saved->Duration == 3.0));
			ASSERT_THAT(IsFalse(ControlBusMixCardModel::IsSubobjectMix(*Saved)));

			// The action keeps its instanced mix, not linked to the asset, and the collection isn't edited.
			ASSERT_THAT(IsTrue(Subsystem->GetInstancedMix(Collection, PlayEventName, 0) == InstancedMix));
			ASSERT_THAT(AreEqual(TransactionCount, GetTransactionCount()));

			FString Error = CaptureError(*TestRunner, TEXT("SaveInstancedMixAsAsset: an asset already exists at"), [this, Collection, &Folder, &AssetName]()
			{
				Subsystem->SaveInstancedMixAsAsset(Collection, PlayEventName, 0, Folder, AssetName);
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			AssetTools.GetWritableFolderPermissionList()->AddDenyListItem("SubsonicSoundTestMixes", Folder);
			Error = CaptureError(*TestRunner, TEXT("SaveInstancedMixAsAsset: cannot create assets in"), [this, Collection, &Folder]()
			{
				Subsystem->SaveInstancedMixAsAsset(Collection, PlayEventName, 0, Folder, TEXT("CBM_Refused"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("SaveInstancedMixAsAsset: AssetName must not be empty"), [this, Collection, &Folder]()
			{
				Subsystem->SaveInstancedMixAsAsset(Collection, PlayEventName, 0, Folder, FString());
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));
		}

		TEST_METHOD(SetParameterValueConformsASoundContainerAsTheDetailsPanelDoes)
		{
			using namespace EventCollectionEditorSubsystemSoundTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			TArray<FSubsonicRemovedBinding> Removed;
			Subsystem->AddParameter(Collection, NAME_None, "Sounds", EPropertyBagPropertyType::Struct, Removed, FSoundContainer::StaticStruct(), true /* bIsPublic */);

			// Sound mode with two waves, as text a script builds; Sound mode keeps one entry.
			USoundWave* First = MakeWave();
			USoundWave* Second = MakeWave();
			const FString Text = FString::Printf(TEXT("(Mode=/Script/SubsonicEngine.SoundContainerMode_Sound(),SoundData=((SoundWave=\"%s\"),(SoundWave=\"%s\")))"), *First->GetPathName(), *Second->GetPathName());
			Subsystem->SetParameterValue(Collection, NAME_None, "Sounds", Text);

			const FSubsonicParameterStore& Parameters = Collection->GetDefinition().GetParameters();
			const FPropertyBagPropertyDesc* Desc = Parameters.FindPropertyDescByName("Sounds");
			ASSERT_THAT(IsNotNull(Desc));
			const uint8* BagMemory = Parameters.GetConstParameters().GetValue().GetMemory();
			ASSERT_THAT(IsNotNull(BagMemory));
			ASSERT_THAT(IsNotNull(Desc->CachedProperty));
			const FSoundContainer* Sounds = Desc->CachedProperty->ContainerPtrToValuePtr<FSoundContainer>(BagMemory);
			ASSERT_THAT(IsTrue(Sounds->IsMode<FSoundContainerMode_Sound>()));
			ASSERT_THAT(AreEqual(1, Sounds->SoundData.Num()));
			ASSERT_THAT(IsTrue(Sounds->SoundData[0].SoundWave.Get() == First));

			// The Details panel's edit source conforms a container no action holds the same way.
			FSoundContainer Expected;
			const UScriptStruct* ContainerStruct = FSoundContainer::StaticStruct();
			ASSERT_THAT(IsNotNull(ContainerStruct->ImportText(*Text, &Expected, nullptr, PPF_None, nullptr, ContainerStruct->GetName())));
			const FSoundContainerRules* Rules = PlayActionCardModel::GetConsumerWithoutAction().Rules;
			ASSERT_THAT(IsNotNull(Rules));
			Expected.Conform(*Rules);
			ASSERT_THAT(AreEqual(Expected.SoundData.Num(), Sounds->SoundData.Num()));

			// One undoable edit.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const FPropertyBagPropertyDesc* UndoneDesc = Collection->GetDefinition().GetParameters().FindPropertyDescByName("Sounds");
			const uint8* UndoneMemory = Collection->GetDefinition().GetParameters().GetConstParameters().GetValue().GetMemory();
			ASSERT_THAT(IsNotNull(UndoneDesc));
			ASSERT_THAT(IsNotNull(UndoneMemory));
			ASSERT_THAT(IsNotNull(UndoneDesc->CachedProperty));
			const FSoundContainer* Undone = UndoneDesc->CachedProperty->ContainerPtrToValuePtr<FSoundContainer>(UndoneMemory);
			ASSERT_THAT(IsTrue(Undone->SoundData.IsEmpty() || Undone->SoundData[0].SoundWave.IsNull()));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		}
	};
} // namespace UE::Subsonic::Editor::Test
