// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicSourceDropdown.h"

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
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicSourceDropdown"


namespace UE::Subsonic::Editor
{
	namespace SourceDropdownPrivate
	{
		// Matches the row's former picker width; an input field's height.
		constexpr float ButtonWidth = 182.0f;
		constexpr float ButtonHeight = 26.0f;

		// The menu's width, and an asset picker page's, which makes room for the picker's search box and list.
		constexpr float MenuWidth = 240.0f;
		constexpr float AssetPickerWidth = 320.0f;
		constexpr float AssetPickerHeight = 300.0f;

		// Keeps a note from widening the menu to one long line.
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

		const FComboButtonStyle* GetComboButtonStyle()
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			return Style ? &Style->GetWidgetStyle<FComboButtonStyle>("SubsonicEditor.SourceComboButton") : &FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton");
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

		// A menu entry, filled while hovered and while IsChecked holds.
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
	} // namespace SourceDropdownPrivate

	void SSubsonicSourceDropdown::Construct(const FArguments& InArgs)
	{
		using namespace SourceDropdownPrivate;

		OnGetRootPage = InArgs._OnGetRootPage;
		const TAttribute<bool> IsTextDim = InArgs._IsTextDim;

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
				.IsEnabled(!InArgs._IsReadOnly)
				.OnGetMenuContent(this, &SSubsonicSourceDropdown::MakeMenu)
				.OnMenuOpenChanged(this, &SSubsonicSourceDropdown::OnMenuOpenChanged)
				.ToolTipText(InArgs._ButtonToolTipText)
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
						.Image(InArgs._Icon)
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f)
					[
						SNew(STextBlock)
						.ColorAndOpacity_Lambda([IsTextDim]()
						{
							return GetColor(IsTextDim.Get(false) ? "SubsonicEditor.SourceMenu.TextDim" : "SubsonicEditor.SourceMenu.Text");
						})
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text(InArgs._Text)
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

	void SSubsonicSourceDropdown::CloseMenu()
	{
		if (ComboButton.IsValid())
		{
			ComboButton->SetIsOpen(false);
		}
	}

	void SSubsonicSourceDropdown::ShowPage(const TSharedRef<SWidget>& Page)
	{
		using namespace SourceDropdownPrivate;

		const TSharedPtr<SBox> PageBox = MenuPageBox.Pin();
		if (!PageBox.IsValid())
		{
			return;
		}

		PageBox->SetContent(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSourceMenuEntry)
				.OnClicked(this, &SSubsonicSourceDropdown::ShowRootPage)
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
				Page
			]);
	}

	void SSubsonicSourceDropdown::ShowRootPage()
	{
		const TSharedPtr<SBox> PageBox = MenuPageBox.Pin();
		if (PageBox.IsValid() && OnGetRootPage.IsBound())
		{
			PageBox->SetContent(OnGetRootPage.Execute());
		}
	}

	TSharedRef<SWidget> SSubsonicSourceDropdown::MakeHeader(const FText& Title)
	{
		using namespace SourceDropdownPrivate;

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
					.Text(Title)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeDivider()
			];
	}

	TSharedRef<SWidget> SSubsonicSourceDropdown::MakeEntry(const FText& Title, const TAttribute<FText>& Subtitle, bool bOpensPage, const TAttribute<bool>& IsChecked, FSimpleDelegate OnClicked, const FText& ToolTipText)
	{
		using namespace SourceDropdownPrivate;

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

		return SNew(SSourceMenuEntry)
			.IsChecked(IsChecked)
			.OnClicked(OnClicked)
			.ToolTipText(ToolTipText)
			[
				Content
			];
	}

	TSharedRef<SWidget> SSubsonicSourceDropdown::MakeNote(const FText& Note)
	{
		using namespace SourceDropdownPrivate;

		return SNew(SBox)
			.Padding(FMargin(10.0f, 6.0f))
			[
				SNew(STextBlock)
				.ColorAndOpacity(GetColor("SubsonicEditor.SourceMenu.TextDim"))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.Text(Note)
				.WrapTextAt(NoteWrapWidth)
			];
	}

	TSharedRef<SWidget> SSubsonicSourceDropdown::MakeAssetPicker(const FAssetPickerConfig& Config)
	{
		using namespace SourceDropdownPrivate;

		IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
		return SNew(SBox)
			.HeightOverride(AssetPickerHeight)
			.WidthOverride(AssetPickerWidth)
			[
				ContentBrowser.CreateAssetPicker(Config)
			];
	}

	FSlateColor SSubsonicSourceDropdown::GetColor(FName Name)
	{
		const ISlateStyle* Style = SourceDropdownPrivate::GetSubsonicStyle();
		return Style ? Style->GetSlateColor(Name) : FSlateColor::UseForeground();
	}

	TSharedRef<SWidget> SSubsonicSourceDropdown::MakeMenu()
	{
		using namespace SourceDropdownPrivate;

		TSharedRef<SWidget> RootPage = OnGetRootPage.IsBound() ? OnGetRootPage.Execute() : SNullWidget::NullWidget;

		// Inset by the panel's one pixel outline, so a filled entry never covers it.
		return SNew(SBorder)
			.BorderImage(GetBrush("SubsonicEditor.SourceMenu.Panel"))
			.Padding(1.0f)
			[
				SAssignNew(MenuPageBox, SBox)
				.MinDesiredWidth(MenuWidth)
				[
					RootPage
				]
			];
	}

	void SSubsonicSourceDropdown::OnMenuOpenChanged(bool bIsOpen)
	{
		// The combo button keeps a closed menu's content until it next opens, so the page goes now, and an asset picker
		// with it.
		if (bIsOpen)
		{
			return;
		}

		const TSharedPtr<SBox> PageBox = MenuPageBox.Pin();
		if (PageBox.IsValid())
		{
			PageBox->SetContent(SNullWidget::NullWidget);
		}
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
