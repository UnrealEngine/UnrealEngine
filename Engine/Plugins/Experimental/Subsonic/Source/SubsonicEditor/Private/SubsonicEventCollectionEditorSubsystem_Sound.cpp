// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionEditorSubsystem.h"

#include "AudioEditorScriptingUtils.h"
#include "Misc/Optional.h"
#include "Sound/SoundWave.h"
#include "SoundControlBusMix.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "SubsonicControlBusMixActionEventViewCustomization.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystemPrivate.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SubsonicSoundContainer.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "SubsonicEventCollectionEditorSubsystem"

namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate
{
	void DescribeInstancedMix(const Core::FSubsonicEventActionDefinition& ActionDefinition, FSubsonicActionDescription& OutDescription)
	{
		const FSubsonicEventAction_ControlBusMixActivate* Activate = ActionDefinition.GetAction().GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
		if (!Activate || !Activate->IsInstanced())
		{
			return;
		}

		const USoundControlBusMix* Mix = Activate->GetMix();
		if (!Mix)
		{
			return;
		}

		for (TFieldIterator<FProperty> It(Mix->GetClass()); It; ++It)
		{
			const FProperty* Property = *It;
			if (IsEditableProperty(*Property))
			{
				FString Value;
				Property->ExportText_InContainer(0, Value, Mix, Mix, nullptr, PPF_None);
				OutDescription.InstancedMixProperties.Add(Property->GetFName(), MoveTemp(Value));
			}
		}
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate

namespace UE::Subsonic::EventCollectionEditorSubsystemSoundPrivate
{
	using namespace EventCollectionEditorSubsystemPrivate;
	using Editor::PlayActionCardModel::FCardAction;

	// The action at ActionIndex of a local event, raising when the index is out of range or the action failed to load.
	const TInstancedStruct<Core::FSubsonicEventActionBase>* FindLocalAction(const TCHAR* FunctionName, USubsonicEventCollection& Collection, FName EventName, int32 ActionIndex)
	{
		const Core::FSubsonicEvent* Event = FindLocalEvent(FunctionName, Collection, EventName);
		if (!Event || !ValidateActionIndex(FunctionName, *Event, EventName, ActionIndex))
		{
			return nullptr;
		}

		if (!ValidateActionLoaded(FunctionName, *Event, EventName, ActionIndex))
		{
			return nullptr;
		}
		return &Event->GetActionCollection()[ActionIndex].GetAction();
	}

	// The card of the action at ActionIndex of a local event, raising unless the action plays from a sound container, as
	// Play Source and Play Sound do.
	TOptional<FCardAction> FindLocalCardAction(const TCHAR* FunctionName, USubsonicEventCollection& Collection, FName EventName, int32 ActionIndex)
	{
		const TInstancedStruct<Core::FSubsonicEventActionBase>* Action = FindLocalAction(FunctionName, Collection, EventName, ActionIndex);
		if (!Action)
		{
			return { };
		}

		const UScriptStruct* ActionStruct = Action->GetScriptStruct();
		TOptional<FCardAction> CardAction = Editor::PlayActionCardModel::FindCardAction(Action->Get(), *ActionStruct);
		if (!CardAction)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("action %d of event '%s' is a %s, which plays no sounds of its own; use a Play Source or a Play Sound"),
				ActionIndex, *EventName.ToString(), *ActionStruct->GetDisplayNameText().ToString()));
		}
		return CardAction;
	}

	// Raises when a binding supplies the whole container, which then takes no edit of its sounds.
	bool ValidateContainerUnbound(const TCHAR* FunctionName, const FCardAction& Action)
	{
		if (!Editor::PlayActionCardModel::IsContainerBound(Action))
		{
			return true;
		}

		const FName ContainerPath = Action.Consumer.ContainerPath;
		const Core::FSubsonicEventActionBase* ActionBase = Action.Action;
		const FName BoundParameter = ActionBase ? ActionBase->GetBoundParameterForProperty(ContainerPath) : NAME_None;
		RaiseError(FunctionName, FString::Printf(TEXT("the sounds are bound to parameter '%s' (at '%s'), which supplies all of them; change the parameter's value instead"),
			*BoundParameter.ToString(), *ContainerPath.ToString()));
		return false;
	}

	// Raises when a binding drives the Sound mode sound, the first entry's wave: a selector would hide it, and no sound may
	// be set over it. Reason says which.
	bool ValidateSoundUnbound(const TCHAR* FunctionName, const FCardAction& Action, const TCHAR* Reason)
	{
		FName BoundPath;
		const FName BoundParameter = Editor::PlayActionCardModel::FindBoundParameter(Action, Editor::PlayActionCardModel::GetSoundPropertyPath(Action), &BoundPath);
		if (BoundParameter.IsNone())
		{
			return true;
		}

		RaiseError(FunctionName, FString::Printf(TEXT("the sound is bound to parameter '%s' (at '%s'), %s; remove the binding in the Event Collection Editor first"),
			*BoundParameter.ToString(), *BoundPath.ToString(), Reason));
		return false;
	}

	FString JoinSoundModeNames(TConstArrayView<UScriptStruct*> Modes)
	{
		TArray<FString> Names;
		for (const UScriptStruct* Mode : Modes)
		{
			Names.Add(Mode->GetName());
		}
		return FString::Join(Names, TEXT(", "));
	}

	// Runs Edit on the action ActionHandle names, then FinishActionEdit, in one undoable edit.
	void TransactSoundEdit(USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle, const FText& Description, TFunctionRef<void(Core::FSubsonicEventActionBase&, const UScriptStruct&)> Edit)
	{
		TransactCollection(Collection, Description, [&Collection, &ActionHandle, Edit](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.FindMutableAction(ActionHandle);
			Core::FSubsonicEventActionBase* Action = ActionDefinition ? ActionDefinition->GetMutableActionBase() : nullptr;
			const UScriptStruct* ActionStruct = ActionDefinition ? ActionDefinition->GetAction().GetScriptStruct() : nullptr;
			if (Action && ActionStruct)
			{
				Edit(*Action, *ActionStruct);
				FinishActionEdit(Collection, Definition, ActionHandle);
			}
		});
	}

	// The instanced mix of the Activate Mix at ActionIndex of a local event, raising when the action is another, uses an asset
	// or has no mix yet.
	USoundControlBusMix* FindInstancedMix(const TCHAR* FunctionName, USubsonicEventCollection& Collection, FName EventName, int32 ActionIndex)
	{
		const TInstancedStruct<Core::FSubsonicEventActionBase>* Action = FindLocalAction(FunctionName, Collection, EventName, ActionIndex);
		if (!Action)
		{
			return nullptr;
		}

		const FSubsonicEventAction_ControlBusMixActivate* Activate = Action->GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
		if (!Activate)
		{
			const UScriptStruct* ActionStruct = Action->GetScriptStruct();
			RaiseError(FunctionName, FString::Printf(TEXT("action %d of event '%s' is a %s, not an Activate Mix"),
				ActionIndex, *EventName.ToString(), *ActionStruct->GetDisplayNameText().ToString()));
			return nullptr;
		}

		if (!Activate->IsInstanced())
		{
			RaiseError(FunctionName, FString::Printf(TEXT("action %d of event '%s' uses a mix asset ('%s'), not an instanced mix; edit the asset, or call SetMixInstanced first"),
				ActionIndex, *EventName.ToString(), *ToDisplayPath(Activate->GetMix())));
			return nullptr;
		}

		USoundControlBusMix* Mix = Activate->GetMix();
		if (!Mix)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("action %d of event '%s' has no instanced mix yet; pass GetAction's copy of it to SetAction, which gives it one"),
				ActionIndex, *EventName.ToString()));
			return nullptr;
		}
		return Mix;
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemSoundPrivate

namespace UE::Subsonic
{
	TArray<UScriptStruct*> USubsonicEventCollectionEditorSubsystem::GetContainerSoundModes()
	{
		// Selector rules only; SetContainerSound sets Sound mode.
		TArray<UScriptStruct*> Modes;
		for (const UScriptStruct* RuleType : Editor::PlayActionCardModel::GetSelectorRuleTypes())
		{
			Modes.Add(const_cast<UScriptStruct*>(RuleType));
		}
		return Modes;
	}

	void USubsonicEventCollectionEditorSubsystem::SetContainerSound(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, USoundWave* Sound)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;
		using namespace Editor::PlayActionCardModel;

		if (!ValidateCollection(TEXT("SetContainerSound"), Collection, EAssetAccess::Write))
		{
			return;
		}

		if (Sound && !CheckCanReadAsset(TEXT("SetContainerSound"), Sound))
		{
			return;
		}

		const TOptional<FCardAction> Action = FindLocalCardAction(TEXT("SetContainerSound"), *Collection, EventName, ActionIndex);
		if (!Action)
		{
			return;
		}

		// The sound must pass CanPlaySound; the consumer's rules then decide what Sound mode keeps.
		const bool bCanPlay = CanPlaySound(Sound);
		const FSoundContainerRules* Rules = Action->Consumer.Rules;
		const bool bConsumerPlaysAlone = !Sound || !Rules || !Rules->CanPlayAlone || Rules->CanPlayAlone(*Sound);
		if (Sound && (!bCanPlay || !bConsumerPlaysAlone))
		{
			const UScriptStruct* ActionStruct = Action->ActionStruct;
			const FString ActionTypeName = ActionStruct ? ActionStruct->GetDisplayNameText().ToString() : FString(TEXT("this action"));
			RaiseError(TEXT("SetContainerSound"), FString::Printf(TEXT("'%s' is a %s, which a %s can't play; use a Sound Wave or a MetaSound"),
				*ToDisplayPath(Sound), *Sound->GetClass()->GetName(), *ActionTypeName));
			return;
		}

		const FString SoundPath = GetSoundPropertyPath(*Action).ToString();
		FName BoundParameter;
		FString BoundPath;
		const Core::FSubsonicEventActionBase* ActionBase = Action->Action;
		if (ActionBase && FindOverlappingBinding(*ActionBase, SoundPath, BoundParameter, BoundPath))
		{
			RaiseError(TEXT("SetContainerSound"), FString::Printf(TEXT("the sound is bound to parameter '%s' (at '%s'); change the parameter's value instead"),
				*BoundParameter.ToString(), *BoundPath));
			return;
		}

		// By path, so a sound that fails to load can still be cleared.
		const TArray<FSoundContainerEntry>& Entries = Action->Sounds.SoundData;
		const FSoftObjectPath HeldPath = Entries.IsEmpty() ? FSoftObjectPath() : Entries[0].SoundWave.ToSoftObjectPath();
		const bool bIsSoundMode = Action->Sounds.IsMode<FSoundContainerMode_Sound>();
		const bool bIsHeld = bIsSoundMode && Entries.Num() <= 1 && HeldPath == FSoftObjectPath(Sound);
		if (bIsHeld)
		{
			return;
		}

		const Core::FActionHandle ActionHandle { .Event = MakeEventHandle(*Collection, EventName), .Index = ActionIndex };
		TransactSoundEdit(*Collection, ActionHandle, LOCTEXT("SetContainerSound", "Set Sound"), [Sound](Core::FSubsonicEventActionBase& MutableAction, const UScriptStruct& ActionStruct)
		{
			ApplySound(MutableAction, ActionStruct, Sound);
		});
	}

	void USubsonicEventCollectionEditorSubsystem::SetContainerSoundMode(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, UScriptStruct* Mode)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;

		if (!ValidateCollection(TEXT("SetContainerSoundMode"), Collection, EAssetAccess::Write))
		{
			return;
		}

		if (Mode == FSoundContainerMode_Sound::StaticStruct())
		{
			RaiseError(TEXT("SetContainerSoundMode"), TEXT("Sound mode is set by SetContainerSound, as the card's drop-down reaches it only through its Sound page; pass a selector rule of GetContainerSoundModes here"));
			return;
		}

		const TArray<UScriptStruct*> Modes = GetContainerSoundModes();
		if (!Modes.Contains(Mode))
		{
			RaiseError(TEXT("SetContainerSoundMode"), FString::Printf(TEXT("'%s' is not a sound mode; use one of %s (see GetContainerSoundModes)"),
				*GetNameSafe(Mode), *JoinSoundModeNames(Modes)));
			return;
		}

		const TOptional<FCardAction> Action = FindLocalCardAction(TEXT("SetContainerSoundMode"), *Collection, EventName, ActionIndex);
		if (!Action || !ValidateContainerUnbound(TEXT("SetContainerSoundMode"), *Action))
		{
			return;
		}

		const UScriptStruct* CurrentMode = Action->Sounds.Mode.GetScriptStruct();
		if (CurrentMode == Mode)
		{
			return;
		}

		// Every mode it takes is a selector rule, which would hide Sound mode's bound sound.
		const bool bIsSelector = Action->Sounds.IsMode<FSoundContainerMode_Selector>();
		if (!bIsSelector && !ValidateSoundUnbound(TEXT("SetContainerSoundMode"), *Action, TEXT("which a selector would hide")))
		{
			return;
		}

		const Core::FActionHandle ActionHandle { .Event = MakeEventHandle(*Collection, EventName), .Index = ActionIndex };
		TransactSoundEdit(*Collection, ActionHandle, LOCTEXT("SetContainerSoundMode", "Set Sound Mode"), [Mode](Core::FSubsonicEventActionBase& MutableAction, const UScriptStruct& ActionStruct)
		{
			Editor::PlayActionCardModel::SwitchSoundMode(MutableAction, ActionStruct, *Mode);
		});
	}

	void USubsonicEventCollectionEditorSubsystem::AddContainerSounds(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, const TArray<USoundWave*>& Sounds)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;
		using namespace Editor::PlayActionCardModel;

		if (!ValidateCollection(TEXT("AddContainerSounds"), Collection, EAssetAccess::Write))
		{
			return;
		}

		if (Sounds.IsEmpty())
		{
			RaiseError(TEXT("AddContainerSounds"), TEXT("Sounds must hold at least one Sound Wave; to remove a wave, call RemoveContainerSound, and to clear Sound mode's sound, call SetContainerSound with None"));
			return;
		}

		for (int32 Index = 0; Index < Sounds.Num(); ++Index)
		{
			const USoundWave* Sound = Sounds[Index];
			if (!Sound)
			{
				RaiseError(TEXT("AddContainerSounds"), FString::Printf(TEXT("Sounds[%d] is None; pass only Sound Waves"), Index));
				return;
			}

			if (!CheckCanReadAsset(TEXT("AddContainerSounds"), Sound))
			{
				return;
			}

			// A selector plays only plain waves; a MetaSound plays in Sound mode alone.
			if (ResolveSoundKind(Sound) != ESoundKind::Wave)
			{
				const TCHAR* Instead = CanPlaySound(Sound) ? TEXT("call SetContainerSound to play it in Sound mode") : TEXT("it can't be played");
				RaiseError(TEXT("AddContainerSounds"), FString::Printf(TEXT("'%s' is a %s, and a selector takes only Sound Waves; %s"),
					*ToDisplayPath(Sound), *Sound->GetClass()->GetName(), Instead));
				return;
			}
		}

		const TOptional<FCardAction> Action = FindLocalCardAction(TEXT("AddContainerSounds"), *Collection, EventName, ActionIndex);
		if (!Action || !ValidateContainerUnbound(TEXT("AddContainerSounds"), *Action))
		{
			return;
		}

		const bool bIsSelector = Action->Sounds.IsMode<FSoundContainerMode_Selector>();
		if (!bIsSelector && !ValidateSoundUnbound(TEXT("AddContainerSounds"), *Action, TEXT("which a selector would hide")))
		{
			return;
		}

		// A selector that holds every wave already writes nothing, while Sound mode still becomes a selector.
		const TArray<USoundWave*> NewWaves = FindNewWaves(*Action, Sounds);
		if (NewWaves.IsEmpty() && bIsSelector)
		{
			return;
		}

		const Core::FActionHandle ActionHandle { .Event = MakeEventHandle(*Collection, EventName), .Index = ActionIndex };
		TransactSoundEdit(*Collection, ActionHandle, LOCTEXT("AddContainerSounds", "Add Waves"), [&NewWaves](Core::FSubsonicEventActionBase& MutableAction, const UScriptStruct& ActionStruct)
		{
			AddWaves(MutableAction, ActionStruct, NewWaves);
		});
	}

	void USubsonicEventCollectionEditorSubsystem::RemoveContainerSound(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, int32 SoundIndex)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;

		if (!ValidateCollection(TEXT("RemoveContainerSound"), Collection, EAssetAccess::Write))
		{
			return;
		}

		const TOptional<FCardAction> Action = FindLocalCardAction(TEXT("RemoveContainerSound"), *Collection, EventName, ActionIndex);
		if (!Action || !ValidateContainerUnbound(TEXT("RemoveContainerSound"), *Action))
		{
			return;
		}

		// Only a selector's entries can be removed; Sound mode keeps its one entry, which a clear empties.
		if (!Action->Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			RaiseError(TEXT("RemoveContainerSound"), FString::Printf(TEXT("action %d of event '%s' is in Sound mode, which keeps its one entry; call SetContainerSound with None to clear its sound"),
				ActionIndex, *EventName.ToString()));
			return;
		}

		const int32 NumSounds = Action->Sounds.SoundData.Num();
		if (NumSounds == 0)
		{
			RaiseError(TEXT("RemoveContainerSound"), FString::Printf(TEXT("SoundIndex %d is out of range; action %d of event '%s' has no sounds"),
				SoundIndex, ActionIndex, *EventName.ToString()));
			return;
		}

		if (!Action->Sounds.SoundData.IsValidIndex(SoundIndex))
		{
			RaiseError(TEXT("RemoveContainerSound"), FString::Printf(TEXT("SoundIndex %d is out of range for action %d of event '%s'; it must be from 0 to %d"),
				SoundIndex, ActionIndex, *EventName.ToString(), NumSounds - 1));
			return;
		}

		const Core::FActionHandle ActionHandle { .Event = MakeEventHandle(*Collection, EventName), .Index = ActionIndex };
		TransactSoundEdit(*Collection, ActionHandle, LOCTEXT("RemoveContainerSound", "Remove Wave"), [SoundIndex](Core::FSubsonicEventActionBase& MutableAction, const UScriptStruct& ActionStruct)
		{
			Editor::PlayActionCardModel::RemoveWave(MutableAction, ActionStruct, SoundIndex);
		});
	}

	USoundControlBusMix* USubsonicEventCollectionEditorSubsystem::GetInstancedMix(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;

		if (!ValidateCollection(TEXT("GetInstancedMix"), Collection, EAssetAccess::Write))
		{
			return nullptr;
		}
		return FindInstancedMix(TEXT("GetInstancedMix"), *Collection, EventName, ActionIndex);
	}

	void USubsonicEventCollectionEditorSubsystem::SetMixInstanced(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, bool bInstanced)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;

		if (!ValidateCollection(TEXT("SetMixInstanced"), Collection, EAssetAccess::Write))
		{
			return;
		}

		const TInstancedStruct<Core::FSubsonicEventActionBase>* Action = FindLocalAction(TEXT("SetMixInstanced"), *Collection, EventName, ActionIndex);
		if (!Action)
		{
			return;
		}

		const FSubsonicEventAction_ControlBusMixBase* MixAction = Action->GetPtr<FSubsonicEventAction_ControlBusMixActivate>();
		if (!MixAction)
		{
			MixAction = Action->GetPtr<FSubsonicEventAction_ControlBusMixDeactivate>();
		}
		if (!MixAction)
		{
			const UScriptStruct* ActionStruct = Action->GetScriptStruct();
			RaiseError(TEXT("SetMixInstanced"), FString::Printf(TEXT("action %d of event '%s' is a %s, not an Activate Mix or a Deactivate Mix"),
				ActionIndex, *EventName.ToString(), *ActionStruct->GetDisplayNameText().ToString()));
			return;
		}

		if (MixAction->IsInstanced() == bInstanced)
		{
			return;
		}

		const Core::FActionHandle ActionHandle { .Event = MakeEventHandle(*Collection, EventName), .Index = ActionIndex };
		const FText Description = bInstanced ? LOCTEXT("UseMixInstance", "Use Mix Instance") : LOCTEXT("UseMixAsset", "Use Mix Asset");
		TransactSoundEdit(*Collection, ActionHandle, Description, [Collection, bInstanced](Core::FSubsonicEventActionBase& MutableAction, const UScriptStruct& ActionStruct)
		{
			Editor::ControlBusMixCardModel::SetMixInstanced(*Collection, MutableAction, ActionStruct, bInstanced);
		});
	}

	void USubsonicEventCollectionEditorSubsystem::CopyInstancedMixFromAsset(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, USoundControlBusMix* Asset)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;

		if (!ValidateCollection(TEXT("CopyInstancedMixFromAsset"), Collection, EAssetAccess::Write))
		{
			return;
		}

		if (!Asset)
		{
			RaiseError(TEXT("CopyInstancedMixFromAsset"), TEXT("Asset must not be null; pass the Control Bus Mix asset to copy"));
			return;
		}

		if (!CheckCanReadAsset(TEXT("CopyInstancedMixFromAsset"), Asset))
		{
			return;
		}

		USoundControlBusMix* InstancedMix = FindInstancedMix(TEXT("CopyInstancedMixFromAsset"), *Collection, EventName, ActionIndex);
		if (!InstancedMix)
		{
			return;
		}

		if (Editor::ControlBusMixCardModel::IsSubobjectMix(*Asset))
		{
			RaiseError(TEXT("CopyInstancedMixFromAsset"), FString::Printf(TEXT("'%s' is an instanced mix, not a mix asset; pass a Control Bus Mix asset"), *ToDisplayPath(Asset)));
			return;
		}

		// Refuses a mix that is engine content or locked by source control, before any edit opens.
		if (!Editor::ControlBusMixCardModel::IsMixWritable(*InstancedMix))
		{
			RaiseError(TEXT("CopyInstancedMixFromAsset"), FString::Printf(TEXT("the instanced mix of action %d of event '%s' can't be written, as engine content or a source-controlled file; check it out first"),
				ActionIndex, *EventName.ToString()));
			return;
		}

		// CopyFromAsset opens its own transaction, which the action edit takes in, so children follow in one undo step.
		const Core::FActionHandle ActionHandle { .Event = MakeEventHandle(*Collection, EventName), .Index = ActionIndex };
		TransactSoundEdit(*Collection, ActionHandle, LOCTEXT("CopyInstancedMixFromAsset", "Copy Mix Settings From Asset"), [InstancedMix, Asset](Core::FSubsonicEventActionBase&, const UScriptStruct&)
		{
			Editor::ControlBusMixCardModel::CopyFromAsset(*InstancedMix, *Asset);
		});
	}

	USoundControlBusMix* USubsonicEventCollectionEditorSubsystem::SaveInstancedMixAsAsset(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, const FString& PackagePath, const FString& AssetName)
	{
		using namespace EventCollectionEditorSubsystemSoundPrivate;

		if (!ValidateCollection(TEXT("SaveInstancedMixAsAsset"), Collection, EAssetAccess::Read))
		{
			return nullptr;
		}

		const USoundControlBusMix* InstancedMix = FindInstancedMix(TEXT("SaveInstancedMixAsAsset"), *Collection, EventName, ActionIndex);
		FString InternalPackagePath;
		if (!InstancedMix
			|| !CheckCanCreateAssetClass(TEXT("SaveInstancedMixAsAsset"), USoundControlBusMix::StaticClass())
			|| !CheckCanCreateAsset(TEXT("SaveInstancedMixAsAsset"), PackagePath, AssetName, InternalPackagePath))
		{
			return nullptr;
		}

		// The package name in the form a save dialog returns.
		USoundControlBusMix* NewMix = Editor::ControlBusMixCardModel::CreateMixAsset(*InstancedMix, InternalPackagePath / AssetName);
		if (!NewMix)
		{
			RaiseError(TEXT("SaveInstancedMixAsAsset"), FString::Printf(TEXT("an object already exists at '%s'; pass another AssetName"), *ToDisplayPath(InternalPackagePath / AssetName)));
			return nullptr;
		}
		return NewMix;
	}
} // namespace UE::Subsonic

#undef LOCTEXT_NAMESPACE
