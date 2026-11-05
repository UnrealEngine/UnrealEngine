// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicPlayActionSourceButton.h"

#include "Algo/Count.h"
#include "AssetRegistry/AssetData.h"
#include "ContentBrowserDelegates.h"
#include "IContentBrowserSingleton.h"
#include "Misc/Attribute.h"
#include "Sound/SoundWave.h"
#include "SSubsonicPlayActionCard.h"
#include "SSubsonicSourceDropdown.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "Styling/AppStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "UObject/Class.h"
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

		const FSubsonicEventAction_GeneratorSourcePlay* FindPlayAction(const FActionEventViewContext& Context)
		{
			return Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
		}

		// The waves a selector can pick, as the card's collapsed summary counts them: empty and unplayable entries are
		// left out.
		int32 CountPickableWaves(const FSubsonicEventAction_GeneratorSourcePlay& Action)
		{
			return Algo::CountIf(Action.Context.Sounds, [](const TObjectPtr<USoundWave>& Wave)
			{
				return PlayActionCardModel::ResolveSoundKind(Wave) == PlayActionCardModel::ESoundKind::Wave;
			});
		}

		// Sound mode plays an exact SoundWave or a MetaSound, and the picker lists USoundWave and every subclass.
		bool ShouldFilterSoundAsset(const FAssetData& Asset)
		{
			return !PlayActionCardModel::IsPlayableSoundAsset(Asset);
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
		return PlayActionSourceButtonPrivate::GetBrush(IsSoundModeChosen(FGeneratorSourceSoundMode_Selector::StaticStruct()) ? "SubsonicEditor.Shuffle" : "SubsonicEditor.Speaker");
	}

	FText SSubsonicPlayActionSourceButton::GetButtonText() const
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionSourceButtonPrivate::FindPlayAction(Context);
		if (!Action)
		{
			return FText::GetEmpty();
		}

		if (Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>())
		{
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Selection"), Action->Context.SoundMode.GetScriptStruct()->GetDisplayNameText());
			Arguments.Add(TEXT("NumWaves"), PlayActionSourceButtonPrivate::CountPickableWaves(*Action));
			return FText::Format(LOCTEXT("SelectorButtonText", "{Selection} ({NumWaves} {NumWaves}|plural(one=wave,other=waves))"), Arguments);
		}

		const USoundWave* Sound = Action->Context.GetSound();
		return Sound ? FText::FromName(Sound->GetFName()) : LOCTEXT("NoSoundButtonText", "None");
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
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionSourceButtonPrivate::FindPlayAction(Context);
		if (!Action || !Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>())
		{
			return LOCTEXT("SelectorSubtitle", "One of several SoundWaves each play");
		}

		FFormatNamedArguments Arguments;
		Arguments.Add(TEXT("Selection"), Action->Context.SoundMode.GetScriptStruct()->GetDisplayNameText());
		Arguments.Add(TEXT("NumWaves"), PlayActionSourceButtonPrivate::CountPickableWaves(*Action));
		return FText::Format(LOCTEXT("SelectorStateSubtitle", "{Selection}, {NumWaves} {NumWaves}|plural(one=wave,other=waves)"), Arguments);
	}

	FText SSubsonicPlayActionSourceButton::GetSoundSubtitle() const
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionSourceButtonPrivate::FindPlayAction(Context);
		const USoundWave* Sound = Action ? Action->Context.GetSound() : nullptr;
		return Sound ? FText::FromName(Sound->GetFName()) : LOCTEXT("SoundSubtitle", "One SoundWave or MetaSound");
	}

	bool SSubsonicPlayActionSourceButton::IsButtonTextDim() const
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionSourceButtonPrivate::FindPlayAction(Context);
		if (!Action)
		{
			return true;
		}

		const bool bIsEmptySoundMode = Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() && !Action->Context.GetSound();
		return bIsEmptySoundMode;
	}

	bool SSubsonicPlayActionSourceButton::IsSoundModeChosen(const UScriptStruct* ModeType) const
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionSourceButtonPrivate::FindPlayAction(Context);
		const UScriptStruct* CurrentType = Action ? Action->Context.SoundMode.GetScriptStruct() : nullptr;
		return CurrentType && CurrentType->IsChildOf(ModeType);
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeSelectorPage()
	{
		using namespace PlayActionSourceButtonPrivate;

		// A selector made from a bound Sound keeps the binding on its first entry, where the card no longer shows it. A
		// selector's own rule changes leave its bindings alone.
		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
		if (Action && Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() && PlayActionCardModel::IsSoundBound(*Action))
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

		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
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
		if (USoundWave* Sound = Action ? Action->Context.GetSound() : nullptr)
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
					TAttribute<bool>::CreateSP(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, static_cast<const UScriptStruct*>(FGeneratorSourceSoundMode_Sound::StaticStruct())),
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
					TAttribute<bool>::CreateSP(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, static_cast<const UScriptStruct*>(FGeneratorSourceSoundMode_Selector::StaticStruct())),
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
