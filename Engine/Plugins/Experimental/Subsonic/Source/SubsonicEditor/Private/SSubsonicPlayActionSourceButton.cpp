// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicPlayActionSourceButton.h"

#include "Algo/Count.h"
#include "AssetRegistry/AssetData.h"
#include "ContentBrowserDelegates.h"
#include "ContentBrowserModule.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Text/TextLayout.h"
#include "GenericPlatform/ICursor.h"
#include "IContentBrowserSingleton.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Margin.h"
#include "Math/Vector2D.h"
#include "Misc/Attribute.h"
#include "Modules/ModuleManager.h"
#include "Sound/SoundWave.h"
#include "SSubsonicPlayActionCard.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "UObject/Class.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicPlayActionSourceButton"


namespace UE::Subsonic::Editor
{
	namespace PlayActionSourceButtonPrivate
	{
		// The width of the wave picker the drop-down replaced, so rows keep their layout, and an input field's height.
		constexpr float ButtonWidth = 182.0f;
		constexpr float ButtonHeight = 26.0f;

		// The menu's width, and the Sound page's, which makes room for the asset picker's search box and list.
		constexpr float MenuWidth = 240.0f;
		constexpr float AssetPickerWidth = 320.0f;
		constexpr float AssetPickerHeight = 300.0f;

		// Keeps the bound-Sound note from widening the menu to one long line.
		constexpr float NoteWrapWidth = 220.0f;

		const ISlateStyle* GetSubsonicStyle()
		{
			const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			ensureMsgf(Style, TEXT("Missing slate style 'SubsonicStyle'"));
			return Style;
		}

		const FSlateBrush* GetBrush(FName Name)
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			return Style ? Style->GetBrush(Name) : FAppStyle::GetNoBrush();
		}

		FSlateColor GetColor(FName Name)
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			return Style ? Style->GetSlateColor(Name) : FSlateColor::UseForeground();
		}

		const FComboButtonStyle* GetComboButtonStyle()
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			return Style ? &Style->GetWidgetStyle<FComboButtonStyle>("SubsonicEditor.SourceComboButton") : &FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton");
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

		TSharedRef<SWidget> MakeDivider()
		{
			return SNew(SBox)
				.HeightOverride(1.0f)
				[
					SNew(SImage)
					.Image(GetBrush("SubsonicEditor.SourceMenu.Divider"))
				];
		}

		// A menu entry, filled while hovered and while IsChecked holds, which marks the current choice.
		class SSourceMenuEntry : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SSourceMenuEntry)
				: _Padding(FMargin(10.0f, 5.0f))
			{ }
				SLATE_DEFAULT_SLOT(FArguments, Content)
				SLATE_ATTRIBUTE(bool, IsChecked)
				SLATE_EVENT(FSimpleDelegate, OnClicked)
				SLATE_ARGUMENT(FMargin, Padding)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				IsChecked = InArgs._IsChecked;
				OnClicked = InArgs._OnClicked;
				HoveredBrush = GetBrush("SubsonicEditor.SourceMenu.Hovered");
				SelectedBrush = GetBrush("SubsonicEditor.SourceMenu.Selected");

				SetCursor(EMouseCursor::Hand);

				ChildSlot
				[
					SNew(SBorder)
					.BorderImage(this, &SSourceMenuEntry::GetBackground)
					.Padding(InArgs._Padding)
					[
						InArgs._Content.Widget
					]
				];
			}

			virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
			{
				if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
				{
					return FReply::Unhandled();
				}

				OnClicked.ExecuteIfBound();
				return FReply::Handled();
			}

		private:
			const FSlateBrush* GetBackground() const
			{
				if (IsChecked.Get(false))
				{
					return SelectedBrush;
				}

				return IsHovered() ? HoveredBrush : FAppStyle::GetNoBrush();
			}

			TAttribute<bool> IsChecked;
			FSimpleDelegate OnClicked;
			const FSlateBrush* HoveredBrush = nullptr;
			const FSlateBrush* SelectedBrush = nullptr;
		};

		// A two-line entry: a title over a dim subtitle, with a chevron when the entry opens a page.
		TSharedRef<SWidget> MakeEntryContent(const FText& Title, const TAttribute<FText>& Subtitle, bool bOpensPage)
		{
			TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.Text"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
						.Text(Title)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 1.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text(Subtitle)
					]
				];

			if (bOpensPage)
			{
				Content->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SImage)
					.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
					.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
					.Image(FAppStyle::GetBrush("Icons.ChevronRight"))
				];
			}

			return Content;
		}
	} // namespace PlayActionSourceButtonPrivate

	void SSubsonicPlayActionSourceButton::Construct(const FArguments& InArgs)
	{
		using namespace PlayActionSourceButtonPrivate;

		Context = InArgs._Context;

		ChildSlot
		[
			SNew(SBox)
			.HeightOverride(ButtonHeight)
			.WidthOverride(ButtonWidth)
			[
				SAssignNew(ComboButton, SComboButton)
				.ComboButtonStyle(GetComboButtonStyle())
				.ContentPadding(FMargin(8.0f, 0.0f))
				.HasDownArrow(false)
				.IsEnabled(!Context.bIsReadOnly)
				.OnGetMenuContent(this, &SSubsonicPlayActionSourceButton::MakeMenu)
				.OnMenuOpenChanged(this, &SSubsonicPlayActionSourceButton::OnMenuOpenChanged)
				.ToolTipText(this, &SSubsonicPlayActionSourceButton::GetButtonToolTipText)
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.Icon"))
						.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
						.Image(this, &SSubsonicPlayActionSourceButton::GetButtonIcon)
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f)
					[
						SNew(STextBlock)
						.ColorAndOpacity(this, &SSubsonicPlayActionSourceButton::GetButtonTextColor)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text(this, &SSubsonicPlayActionSourceButton::GetButtonText)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.Icon"))
						.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
						.Image(FAppStyle::GetBrush("Icons.ChevronDown"))
					]
				]
			]
		];
	}

	void SSubsonicPlayActionSourceButton::CloseMenu()
	{
		if (ComboButton.IsValid())
		{
			ComboButton->SetIsOpen(false);
		}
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

	FSlateColor SSubsonicPlayActionSourceButton::GetButtonTextColor() const
	{
		using namespace PlayActionSourceButtonPrivate;

		// Dim while there is nothing to name, so the "None" placeholder reads as empty.
		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
		const bool bNamesNothing = !Action || (Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() && !Action->Context.GetSound());
		return GetColor(bNamesNothing ? "SubsonicEditor.SourceMenu.TextDim" : "SubsonicEditor.SourceMenu.Text");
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

	bool SSubsonicPlayActionSourceButton::IsSoundModeChosen(const UScriptStruct* ModeType) const
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionSourceButtonPrivate::FindPlayAction(Context);
		const UScriptStruct* CurrentType = Action ? Action->Context.SoundMode.GetScriptStruct() : nullptr;
		return CurrentType && CurrentType->IsChildOf(ModeType);
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeMenu()
	{
		using namespace PlayActionSourceButtonPrivate;

		// Inset by the panel's one pixel outline, so a filled entry never covers it.
		return SNew(SBorder)
			.BorderImage(GetBrush("SubsonicEditor.SourceMenu.Panel"))
			.Padding(1.0f)
			[
				SAssignNew(MenuPageBox, SBox)
				.MinDesiredWidth(MenuWidth)
				[
					MakeMenuPage(EMenuPage::Source)
				]
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeMenuPage(EMenuPage Page)
	{
		using namespace PlayActionSourceButtonPrivate;

		if (Page == EMenuPage::Source)
		{
			return MakeSourcePage();
		}

		// A page under Source opens with a Back entry that returns to it.
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSourceMenuEntry)
				.OnClicked(this, &SSubsonicPlayActionSourceButton::ShowMenuPage, EMenuPage::Source)
				.Padding(FMargin(10.0f, 5.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
						.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
						.Image(FAppStyle::GetBrush("Icons.ChevronLeft"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.Text(LOCTEXT("BackEntry", "Back"))
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeDivider()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				Page == EMenuPage::Sound ? MakeSoundPage() : MakeSelectorPage()
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeSelectorPage()
	{
		using namespace PlayActionSourceButtonPrivate;

		// A selector made from a bound Sound keeps the binding on its first entry, where the card no longer shows it. A
		// selector's own rule changes leave its bindings alone.
		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
		if (Action && Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() && PlayActionCardModel::IsSoundBound(*Action))
		{
			return SNew(SBox)
				.Padding(FMargin(10.0f, 6.0f))
				[
					SNew(STextBlock)
					.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.Text(LOCTEXT("SelectorBoundNote", "A parameter binding drives the Sound; unbind it in the Inspector to make this action a selector."))
					.WrapTextAt(NoteWrapWidth)
				];
		}

		TSharedRef<SVerticalBox> Page = SNew(SVerticalBox);
		for (const UScriptStruct* RuleType : PlayActionCardModel::GetSelectorRuleTypes())
		{
			Page->AddSlot()
			.AutoHeight()
			[
				SNew(SSourceMenuEntry)
				.IsChecked(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, RuleType)
				.OnClicked(this, &SSubsonicPlayActionSourceButton::OnSelectionChosen, RuleType)
				[
					MakeEntryContent(RuleType->GetDisplayNameText(), RuleType->GetToolTipText(), false)
				]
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
			return SNew(SBox)
				.Padding(FMargin(10.0f, 6.0f))
				[
					SNew(STextBlock)
					.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
					.Text(LOCTEXT("SoundBoundNote", "A parameter binding drives the Sound; unbind it in the Inspector to pick one here."))
					.WrapTextAt(NoteWrapWidth)
				];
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

		IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
		return SNew(SBox)
			.HeightOverride(AssetPickerHeight)
			.WidthOverride(AssetPickerWidth)
			[
				ContentBrowser.CreateAssetPicker(PickerConfig)
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionSourceButton::MakeSourcePage()
	{
		using namespace PlayActionSourceButtonPrivate;

		FSlateFontInfo HeaderFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
		HeaderFont.LetterSpacing = 50;

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.Padding(FMargin(8.0f, 4.0f))
				[
					SNew(STextBlock)
					.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
					.Font(HeaderFont)
					.Text(LOCTEXT("SourceMenuHeader", "Source"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeDivider()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSourceMenuEntry)
				.IsChecked(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, static_cast<const UScriptStruct*>(FGeneratorSourceSoundMode_Sound::StaticStruct()))
				.OnClicked(this, &SSubsonicPlayActionSourceButton::ShowMenuPage, EMenuPage::Sound)
				.ToolTipText(LOCTEXT("SoundEntryTooltip", "Play one Sound: a SoundWave, shaped on the card, or a MetaSound, whose parameters are set in the Inspector."))
				[
					MakeEntryContent(LOCTEXT("SoundEntry", "Sound"), TAttribute<FText>::CreateSP(this, &SSubsonicPlayActionSourceButton::GetSoundSubtitle), true)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSourceMenuEntry)
				.IsChecked(this, &SSubsonicPlayActionSourceButton::IsSoundModeChosen, static_cast<const UScriptStruct*>(FGeneratorSourceSoundMode_Selector::StaticStruct()))
				.OnClicked(this, &SSubsonicPlayActionSourceButton::ShowMenuPage, EMenuPage::Selector)
				.ToolTipText(LOCTEXT("SelectorEntryTooltip", "Pick one of several SoundWaves each time the action plays, by the rule chosen here. Waves dropped on the card are added to it."))
				[
					MakeEntryContent(LOCTEXT("SelectorEntry", "Selector"), TAttribute<FText>::CreateSP(this, &SSubsonicPlayActionSourceButton::GetSelectorSubtitle), true)
				]
			];
	}

	void SSubsonicPlayActionSourceButton::OnMenuOpenChanged(bool bIsOpen)
	{
		// The combo button keeps a closed menu's content until it next opens, so the page goes now, and an asset picker
		// with it.
		if (!bIsOpen)
		{
			if (const TSharedPtr<SBox> PageBox = MenuPageBox.Pin())
			{
				PageBox->SetContent(SNullWidget::NullWidget);
			}
		}
	}

	void SSubsonicPlayActionSourceButton::OnSelectionChosen(const UScriptStruct* RuleType)
	{
		if (RuleType)
		{
			SSubsonicPlayActionCard::SetSoundMode(Context, *RuleType);
		}
		CloseMenu();
	}

	void SSubsonicPlayActionSourceButton::OnSoundPicked(const FAssetData& Asset)
	{
		// A sound that fails to load is ignored rather than clearing the Sound.
		if (USoundWave* Sound = Cast<USoundWave>(Asset.GetAsset()))
		{
			SSubsonicPlayActionCard::SetSound(Context, Sound);
			CloseMenu();
		}
	}

	void SSubsonicPlayActionSourceButton::ShowMenuPage(EMenuPage Page)
	{
		if (const TSharedPtr<SBox> PageBox = MenuPageBox.Pin())
		{
			PageBox->SetContent(MakeMenuPage(Page));
		}
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
