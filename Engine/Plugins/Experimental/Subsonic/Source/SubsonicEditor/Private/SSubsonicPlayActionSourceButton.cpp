// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicPlayActionSourceButton.h"

#include "Algo/Count.h"
#include "AssetRegistry/AssetData.h"
#include "ContentBrowserDelegates.h"
#include "IContentBrowserSingleton.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Sound/SoundWave.h"
#include "SSubsonicPlayActionCard.h"
#include "SSubsonicSourceDropdown.h"
#include "Styling/AppStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SubsonicSoundContainer.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SubsonicPlayActionSourceButton"


namespace UE::Subsonic::Editor
{
	namespace PlayActionSourceButtonPrivate
	{
		const FSlateBrush* GetBrush(FName Name)
		{
			const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			ensureMsgf(Style, TEXT("Missing slate style 'SubsonicStyle'"));
			return Style ? Style->GetBrush(Name) : FAppStyle::GetNoBrush();
		}

		// The waves a selector can pick under the action's rules: empty and unplayable entries are left out. Reads only loaded waves, as it runs every frame and must never load one; the card and its summary,
		// built with the row, load them.
		int32 CountPickableWaves(const PlayActionCardModel::FCardAction& Action)
		{
			return Algo::CountIf(Action.Sounds.SoundData, [&Action](const FSoundContainerEntry& Entry)
			{
				const USoundWave* Wave = Entry.SoundWave.Get();
				return Wave && PlayActionCardModel::CanSelectWave(Action, *Wave);
			});
		}

		// Sound mode's sound, from its path, so a text read every frame never loads it. Unset while there is none.
		TOptional<FText> GetSoundName(const PlayActionCardModel::FCardAction& Action)
		{
			const TArray<FSoundContainerEntry>& Entries = Action.Sounds.SoundData;
			if (!Action.Sounds.IsMode<FSoundContainerMode_Sound>() || Entries.IsEmpty() || Entries[0].SoundWave.IsNull())
			{
				return { };
			}

			// The loaded object's name, which a redirect from a renamed asset leads to where the stored path does not.
			if (const USoundWave* Loaded = Entries[0].SoundWave.Get())
			{
				return FText::FromString(Loaded->GetName());
			}

			// Else the name the path holds: the asset's, or a subobject's, the last of its sub-path.
			const FSoftObjectPath Path = Entries[0].SoundWave.ToSoftObjectPath();
			const FString SubPath = Path.GetSubPathString();
			if (SubPath.IsEmpty())
			{
				return FText::FromString(Path.GetAssetName());
			}

			int32 SeparatorIndex = INDEX_NONE;
			SubPath.FindLastChar(TEXT('.'), SeparatorIndex);
			return FText::FromString(SubPath.Mid(SeparatorIndex + 1));
		}

		// Sound mode plays an exact SoundWave or a MetaSound, and the picker lists USoundWave and every subclass.
		bool ShouldFilterSoundAsset(const FAssetData& Asset)
		{
			return !PlayActionCardModel::IsPlayableSoundAsset(Asset);
		}

		// The note both pages show while a binding drives the whole container, which supplies the mode and every entry.
		FText MakeSoundsBoundNote()
		{
			return LOCTEXT("SoundsBoundNote", "A parameter binding drives the sounds; unbind them with the bind button that ends the action's header to change them here.");
		}
	} // namespace PlayActionSourceButtonPrivate

	void SSubsonicPlayActionSourceButton::Construct(const FArguments& InArgs)
	{
		Context = InArgs._Context;

		ChildSlot
		[
			SAssignNew(Dropdown, SSubsonicSourceDropdown)
			.Icon(this, &SSubsonicPlayActionSourceButton::GetButtonIcon)
			.Text(this, &SSubsonicPlayActionSourceButton::GetButtonText)
			.IsTextDim(this, &SSubsonicPlayActionSourceButton::IsButtonTextDim)
			.ButtonToolTipText(this, &SSubsonicPlayActionSourceButton::GetButtonToolTipText)
			.IsReadOnly(Context.bIsReadOnly)
			.OnGetRootPage(this, &SSubsonicPlayActionSourceButton::MakeSourcePage)
		];
	}

	const FSlateBrush* SSubsonicPlayActionSourceButton::GetButtonIcon() const
	{
		return PlayActionSourceButtonPrivate::GetBrush(IsSoundModeChosen(FSoundContainerMode_Selector::StaticStruct()) ? "SubsonicEditor.Shuffle" : "SubsonicEditor.Speaker");
	}

	FText SSubsonicPlayActionSourceButton::GetButtonText() const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return FText::GetEmpty();
		}

		if (Action->Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Selection"), Action->Sounds.Mode.GetScriptStruct()->GetDisplayNameText());
			Arguments.Add(TEXT("NumWaves"), PlayActionSourceButtonPrivate::CountPickableWaves(*Action));
			return FText::Format(LOCTEXT("SelectorButtonText", "{Selection} ({NumWaves} {NumWaves}|plural(one=wave,other=waves))"), Arguments);
		}

		return PlayActionSourceButtonPrivate::GetSoundName(*Action).Get(LOCTEXT("NoSoundButtonText", "None"));
	}

	FText SSubsonicPlayActionSourceButton::GetButtonToolTipText() const
	{
		if (Context.bIsReadOnly)
		{
			return LOCTEXT("ReadOnlyTooltip", "Inherited: edit the sound on the ancestor that authors this action.");
		}

		return LOCTEXT("SourceButtonTooltip", "What this action plays. Sound plays one SoundWave or MetaSound; Selector picks one of several SoundWaves each time the action plays. Sounds dropped on the row or the card set or add to it.");
	}

	FText SSubsonicPlayActionSourceButton::GetSelectorSubtitle() const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !Action->Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			return LOCTEXT("SelectorSubtitle", "One of several SoundWaves each play");
		}

		FFormatNamedArguments Arguments;
		Arguments.Add(TEXT("Selection"), Action->Sounds.Mode.GetScriptStruct()->GetDisplayNameText());
		Arguments.Add(TEXT("NumWaves"), PlayActionSourceButtonPrivate::CountPickableWaves(*Action));
		return FText::Format(LOCTEXT("SelectorStateSubtitle", "{Selection}, {NumWaves} {NumWaves}|plural(one=wave,other=waves)"), Arguments);
	}

	FText SSubsonicPlayActionSourceButton::GetSoundSubtitle() const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		const TOptional<FText> SoundName = Action ? PlayActionSourceButtonPrivate::GetSoundName(*Action) : TOptional<FText>();
		return SoundName.Get(LOCTEXT("SoundSubtitle", "One SoundWave or MetaSound"));
	}

	bool SSubsonicPlayActionSourceButton::IsButtonTextDim() const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return true;
		}

		const bool bIsEmptySoundMode = Action->Sounds.IsMode<FSoundContainerMode_Sound>() && !PlayActionSourceButtonPrivate::GetSoundName(*Action).IsSet();
		return bIsEmptySoundMode;
	}

	bool SSubsonicPlayActionSourceButton::IsSoundModeChosen(const UScriptStruct* ModeType) const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		const UScriptStruct* CurrentType = Action ? Action->Sounds.Mode.GetScriptStruct() : nullptr;
		return CurrentType && CurrentType->IsChildOf(ModeType);
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeSelectorPage()
	{
		using namespace PlayActionSourceButtonPrivate;

		// A selector made from a bound Sound keeps the binding on its first entry, where the card no longer shows it. A
		// selector's own rule changes leave its bindings alone.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (Action && PlayActionCardModel::IsContainerBound(*Action))
		{
			return SSubsonicSourceDropdown::MakeNote(PlayActionSourceButtonPrivate::MakeSoundsBoundNote());
		}
		if (Action && Action->Sounds.IsMode<FSoundContainerMode_Sound>() && PlayActionCardModel::IsSoundBound(*Action))
		{
			return SSubsonicSourceDropdown::MakeNote(LOCTEXT("SelectorBoundNote", "A parameter binding drives the Sound; unbind it in the Inspector to make this action a selector."));
		}

		TSharedRef<SVerticalBox> Page = SNew(SVerticalBox);
		for (const UScriptStruct* RuleType : PlayActionCardModel::GetSelectorRuleTypes())
		{
			Page->AddSlot()
			.AutoHeight()
			[
				SSubsonicSourceDropdown::MakeEntry(
					RuleType->GetDisplayNameText(),
					RuleType->GetToolTipText(),
					false,
					TAttribute<bool>::CreateSP(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, RuleType),
					FSimpleDelegate::CreateSP(this, &SSubsonicPlayActionSourceButton::OnSelectionChosen, RuleType))
			];
		}

		return Page;
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeSoundPage()
	{
		using namespace PlayActionSourceButtonPrivate;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (Action && PlayActionCardModel::IsContainerBound(*Action))
		{
			return SSubsonicSourceDropdown::MakeNote(MakeSoundsBoundNote());
		}
		if (Action && PlayActionCardModel::IsSoundBound(*Action))
		{
			return SSubsonicSourceDropdown::MakeNote(LOCTEXT("SoundBoundNote", "A parameter binding drives the Sound; unbind it in the Inspector to pick one here."));
		}

		FAssetPickerConfig PickerConfig;
		PickerConfig.Filter.ClassPaths.Add(USoundWave::StaticClass()->GetClassPathName());
		PickerConfig.Filter.bRecursiveClasses = true;
		PickerConfig.OnShouldFilterAsset = FOnShouldFilterAsset::CreateStatic(&ShouldFilterSoundAsset);
		PickerConfig.OnAssetSelected = FOnAssetSelected::CreateSP(this, &SSubsonicPlayActionSourceButton::OnSoundPicked);
		PickerConfig.InitialAssetViewType = EAssetViewType::List;
		PickerConfig.SelectionMode = ESelectionMode::Single;
		PickerConfig.bAddFilterUI = false;
		PickerConfig.bAllowDragging = false;
		PickerConfig.bAllowNullSelection = false;
		PickerConfig.bFocusSearchBoxWhenOpened = true;
		PickerConfig.bShowBottomToolbar = false;
		if (USoundWave* Sound = Action ? PlayActionCardModel::LoadSound(*Action) : nullptr)
		{
			PickerConfig.InitialAssetSelection = FAssetData(Sound);
		}

		return SSubsonicSourceDropdown::MakeAssetPicker(PickerConfig);
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeSourcePage()
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SSubsonicSourceDropdown::MakeHeader(LOCTEXT("SourceMenuHeader", "Source"))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SSubsonicSourceDropdown::MakeEntry(
					LOCTEXT("SoundEntry", "Sound"),
					TAttribute<FText>::CreateSP(this, &SSubsonicPlayActionSourceButton::GetSoundSubtitle),
					true,
					TAttribute<bool>::CreateSP(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, static_cast<const UScriptStruct*>(FSoundContainerMode_Sound::StaticStruct())),
					FSimpleDelegate::CreateSP(this, &SSubsonicPlayActionSourceButton::ShowSoundPage),
					LOCTEXT("SoundEntryTooltip", "Play one Sound: a SoundWave, shaped on the card, or a MetaSound, whose parameters are set in the Inspector."))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SSubsonicSourceDropdown::MakeEntry(
					LOCTEXT("SelectorEntry", "Selector"),
					TAttribute<FText>::CreateSP(this, &SSubsonicPlayActionSourceButton::GetSelectorSubtitle),
					true,
					TAttribute<bool>::CreateSP(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, static_cast<const UScriptStruct*>(FSoundContainerMode_Selector::StaticStruct())),
					FSimpleDelegate::CreateSP(this, &SSubsonicPlayActionSourceButton::ShowSelectorPage),
					LOCTEXT("SelectorEntryTooltip", "Pick one of several SoundWaves each time the action plays, by the rule chosen here. Waves dropped on the card are added to it."))
			];
	}

	void SSubsonicPlayActionSourceButton::OnSelectionChosen(const UScriptStruct* RuleType)
	{
		if (RuleType)
		{
			SSubsonicPlayActionCard::SetSoundMode(Context, *RuleType);
		}
		Dropdown->CloseMenu();
	}

	void SSubsonicPlayActionSourceButton::OnSoundPicked(const FAssetData& Asset)
	{
		// A sound that fails to load is ignored rather than clearing the Sound.
		if (USoundWave* Sound = Cast<USoundWave>(Asset.GetAsset()))
		{
			SSubsonicPlayActionCard::SetSound(Context, Sound);
			Dropdown->CloseMenu();
		}
	}

	void SSubsonicPlayActionSourceButton::ShowSelectorPage()
	{
		Dropdown->ShowPage(MakeSelectorPage());
	}

	void SSubsonicPlayActionSourceButton::ShowSoundPage()
	{
		Dropdown->ShowPage(MakeSoundPage());
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
