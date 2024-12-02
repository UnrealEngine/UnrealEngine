// Copyright Epic Games, Inc. All Rights Reserved.

#include "SContentBrowserSourceTree.h"

#include "ContentBrowserStyle.h"
#include "Framework/Layout/IScrollableWidget.h"
#include "Misc/ConfigCacheIni.h"
#include "SContentBrowser.h"
#include "SlateOptMacros.h"
#include "SourcesSearch.h"
#include "SSearchToggleButton.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ContentBrowser"

using namespace UE::ContentBrowser::Private;

namespace UE::Editor::ContentBrowser::Private
{
	static constexpr float MinBodyHeight = 88.0f;

	BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

	void SContentBrowserSourceTree::FSlot::Construct(const FChildren& SlotOwner, FSlotArguments&& InArgs)
	{
		TSlotBase<FSlot>::Construct(SlotOwner, MoveTemp(InArgs));

		check(EntryWidget.IsValid() || InArgs._AreaWidget.IsValid());

		EntryWidget = InArgs._AreaWidget;

		ExpandedSizeRule = InArgs._ExpandedSizeRule.Get(SSplitter::ESizeRule::FractionOfParent);

		if (InArgs._Visibility.IsSet())
		{
			EntryVisibility = InArgs._Visibility;
		}
		else
		{
			EntryVisibility = EVisibility::Visible;
		}

		if (InArgs._HeaderHeight.IsSet())
		{
			HeaderHeight = InArgs._HeaderHeight.GetValue();
		}
		else
		{
			HeaderHeight =
				IsNewStyleEnabled()
				? 36.0f
				: 26.0f + 3.0f;
		}

		SlotSize = InitialSlotSize = InArgs._Size.Get(0.5f);
	}

	SSplitter::ESizeRule SContentBrowserSourceTree::FSlot::GetExpandedSizeRule() const
	{
		// If the slot is empty, we size to content (to enforce a fixed size and disallow resizing)
		return EntryWidget->IsExpanded() && IsVisible() && !EntryWidget->IsEmpty()
			? ExpandedSizeRule
			: SSplitter::ESizeRule::SizeToContent;
	}

	float SContentBrowserSourceTree::FSlot::GetMinHeight() const
	{
		return IsVisible()
			? EntryWidget->IsExpanded() ? HeaderHeight + MinBodyHeight : HeaderHeight
			: 0.0f;
	}

	float SContentBrowserSourceTree::FSlot::GetInitialSlotSize() const
	{
		return InitialSlotSize;
	}

	float SContentBrowserSourceTree::FSlot::GetSlotSize() const
	{
 		return SlotSize;
	}

	TSharedPtr<SContentBrowserSourceTreeArea> SContentBrowserSourceTree::FSlot::GetEntryWidget() const
	{
		return EntryWidget;
	}

	bool SContentBrowserSourceTree::FSlot::IsVisible() const
	{
		return EntryVisibility.Get() == EVisibility::Visible;
	}

	void SContentBrowserSourceTree::FSlot::OnSlotResized(float InNewSize)
	{
		SlotSize = InNewSize;
	}

	SContentBrowserSourceTree::FSlot::FSlotArguments SContentBrowserSourceTree::Slot()
	{
		return FSlot::FSlotArguments(MakeUnique<FSlot>());
	}

	SContentBrowserSourceTree::FScopedWidgetSlotArguments SContentBrowserSourceTree::AddSlot()
	{
		return FScopedWidgetSlotArguments{ MakeUnique<FSlot>(), Slots, INDEX_NONE,
			[this, HostSplitter = Splitter](const FSlot* InSlotAdded, int32 InSlotIdx)
			{
				// When the slot is added, also add it to the splitter
				HostSplitter->AddSlot()
				.Value(InSlotAdded->GetInitialSlotSize())
				.SizeRule(this, &SContentBrowserSourceTree::GetExpandedSizeRule, InSlotIdx)
				.MinSize(this, &SContentBrowserSourceTree::GetMinHeight, InSlotIdx)
				[
					InSlotAdded->GetEntryWidget().ToSharedRef()
				];
			}};
	}

	float SContentBrowserSourceTree::GetMinHeight(const int32 InSlotIdx) const
	{
		if (Slots.IsValidIndex(InSlotIdx))
		{
			return Slots[InSlotIdx].GetMinHeight();
		}

		return 0.0f;
	}

	SSplitter::ESizeRule SContentBrowserSourceTree::GetExpandedSizeRule(const int32 InSlotIdx) const
	{
		if (Slots.IsValidIndex(InSlotIdx))
		{
			return Slots[InSlotIdx].GetExpandedSizeRule();
		}

		return SSplitter::FractionOfParent;
	}

	float SContentBrowserSourceTree::GetSlotSize(const int32 InSlotIdx) const
	{
		if (Slots.IsValidIndex(InSlotIdx))
		{
			return Slots[InSlotIdx].GetSlotSize();
		}

		return 0.0f;
	}

	void SContentBrowserSourceTree::OnSlotResized(float InNewSize, const int32 InSlotIdx)
	{
		if (Slots.IsValidIndex(InSlotIdx))
		{
			Slots[InSlotIdx].OnSlotResized(InNewSize);
		}
	}

	void SContentBrowserSourceTree::Construct(const FArguments& InArgs)
	{
		constexpr float SourceTreeSectionPadding = 2.0f;
		constexpr float SourceTreeSectionHandleSize = 8.0f;
		constexpr float SourceTreeHeaderHeight = 36.0f;

		SAssignNew(Splitter, SSplitter)
		.Style(&FContentBrowserStyle::Get().GetWidgetStyle<FSplitterStyle>("ContentBrowser.Splitter"))
		.Clipping(EWidgetClipping::ClipToBounds)
		.PhysicalSplitterHandleSize(SourceTreeSectionPadding)
		.HitDetectionSplitterHandleSize(SourceTreeSectionHandleSize)
		.Orientation(EOrientation::Orient_Vertical)
		.MinimumSlotHeight(SourceTreeHeaderHeight);

		for (const FSlot::FSlotArguments& Slot : InArgs._Slots)
		{
			AddSlot()
			.AreaWidget(Slot._AreaWidget)
			.Size(Slot._Size)
			.Visibility(Slot._Visibility);
		}

		ChildSlot
		.HAlign(HAlign_Fill)
	    .VAlign(VAlign_Fill)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.FillContentHeight(1.0f)
			[
				Splitter.ToSharedRef()
			]

			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Top)
			.FillContentHeight(1.0f, 0.0f)
			[
				SNew(SColorBlock)
				.Color(FLinearColor::Green)
				.Size(FVector2D(0, 0))
			]
		];
	}

	void SContentBrowserSourceTree::SaveSettings(const FName& InInstanceName) const
	{
		static const FString SettingsIniSection = SContentBrowser::SettingsIniSection;
		const FString& SettingsString = InInstanceName.ToString();

		for (int32 SlotIndex = 0; SlotIndex < Splitter->GetChildren()->Num(); SlotIndex++)
		{
			float SplitterSize = Splitter->SlotAt(SlotIndex).GetSizeValue();
			GConfig->SetFloat(*SettingsIniSection, *(SettingsString + FString::Printf(TEXT(".FavoriteSplitter.SlotSize%d"), SlotIndex)), SplitterSize, GEditorPerProjectIni);
		}
	}

	void SContentBrowserSourceTree::LoadSettings(const FName& InInstanceName)
	{
		static const FString SettingsIniSection = SContentBrowser::SettingsIniSection;
		const FString& SettingsString = InInstanceName.ToString();

		for (int32 SlotIndex = 0; SlotIndex < Splitter->GetChildren()->Num(); SlotIndex++)
		{
			float SplitterSize = Splitter->SlotAt(SlotIndex).GetSizeValue();
			GConfig->GetFloat(*SettingsIniSection, *(SettingsString + FString::Printf(TEXT(".FavoriteSplitter.SlotSize%d"), SlotIndex)), SplitterSize, GEditorPerProjectIni);
			Splitter->SlotAt(SlotIndex).SetSizeValue(SplitterSize);
		}
	}

	void SContentBrowserSourceTreeArea::Construct(
		const FArguments& InArgs,
		const FName InId,
		const TSharedPtr<FSourcesSearch>& InSearch,
		TSharedRef<IScrollableWidget> InBody)
	{
		check(!InId.IsNone());

		Id = InId;
		bIsEmpty = InArgs._IsEmpty;
		OnExpansionChanged = InArgs._OnExpansionChanged;
		BodyScrollableWidget = InBody;

		static const float HorizontalPadding =
			UE::Editor::ContentBrowser::IsNewStyleEnabled()
			? 10.0f
			: 4.0f;

		static const float VerticalHeaderPadding =
			UE::Editor::ContentBrowser::IsNewStyleEnabled()
			? HorizontalPadding - 4.0f
			: 0.0f;

		static const float SearchButtonRightPadding =
			UE::Editor::ContentBrowser::IsNewStyleEnabled()
			? 0.0f
			: 4.0f;

		static constexpr float EmptyBodyLabelPadding = 8.0f;

		static const FMargin HeaderPadding = FMargin(HorizontalPadding, VerticalHeaderPadding);

		TSharedPtr<SWidget> SearchButtonWidget = SNullWidget::NullWidget;
		if (InSearch.IsValid())
		{
			Search = InSearch;
			SearchButtonWidget =
				SAssignNew(SearchToggleButton, SSearchToggleButton, Search->GetWidget())
				.Visibility(this, &SContentBrowserSourceTreeArea::GetHeaderSearchActionVisibility)
				.OnSearchBoxShown_Lambda([this]() { SetExpanded(true); });
		}

		TAttribute<int32> BodyContentIndexAttribute;
		if (UE::Editor::ContentBrowser::IsNewStyleEnabled()
			&& (InArgs._IsEmpty.IsSet() || InArgs._IsEmpty.IsBound()))
		{
			BodyContentIndexAttribute = TAttribute<int32>::Create(
			TAttribute<int32>::FGetter::CreateSPLambda(
				this,
				[IsEmptyAttribute = InArgs._IsEmpty]()
			{
				return IsEmptyAttribute.Get() ? 1 : 0;
			}));
		}
		else
		{
			BodyContentIndexAttribute.Set(0);
		}

		ChildSlot
		[
			SAssignNew(ExpandableArea, SExpandableArea)
			.Style(&FContentBrowserStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ContentBrowser.AssetTreeExpandableArea"))
			.BorderImage(FContentBrowserStyle::Get().GetBrush("ContentBrowser.AssetTreeHeaderBrush"))
			.BodyBorderImage(FContentBrowserStyle::Get().GetBrush("ContentBrowser.AssetTreeBodyBrush"))
			.HeaderPadding(HeaderPadding)
			.Visibility(InArgs._Visibility)
			.Padding(0.0f)
			.AllowAnimatedTransition(true)
			.OnAreaExpansionChanged(this, &SContentBrowserSourceTreeArea::OnAreaExpansionChanged)
			.HeaderContent()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Visibility(EVisibility::HitTestInvisible) // Allows click-through to the expander button
					.Text(InArgs._Label)
					.TextStyle(FAppStyle::Get(), "ButtonText")
					.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
				]

				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Fill)
				.HAlign(HAlign_Right)
				.AutoWidth()
				.Padding(0.0f)
				[
					InArgs._HeaderContent.Widget
				]

				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Right)
				.AutoWidth()
				.Padding(FMargin(HorizontalPadding, 0.0f, SearchButtonRightPadding, 0.0f))
				[
					SearchButtonWidget.ToSharedRef()
				]
			]
			.BodyContent()
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex(BodyContentIndexAttribute)

				+ SWidgetSwitcher::Slot()
				.Padding(0)
				[
					SNew(SVerticalBox)

					// Search bar (if applicable)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						// Should blend in visually with the header but technically acts like part of the body
						SNew(SBorder)
						.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
						.Padding(FMargin(HorizontalPadding, 2.0f))
						[
							Search->GetWidget()
						]
					]

					+ SVerticalBox::Slot()
					.Padding(FMargin(0, 1))
					[
						// Surround scrollable with a scrollbox (adds drop shadows)
						SNew(SScrollBorder, InBody)
						[
							BodyScrollableWidget->GetScrollWidget()
						]
					]
				]

				+ SWidgetSwitcher::Slot()
				.Padding(0)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
					.Padding(0)
					[
						SNew(SBox)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Top)
						.HeightOverride(MinBodyHeight)
						.Padding(EmptyBodyLabelPadding)
						[
							SNew(SRichTextBlock)
							.Text(InArgs._EmptyBodyLabel)
							.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("RichTextBlock.Italic"))
							.AutoWrapText(true)
							.DecoratorStyleSet(&FAppStyle::Get())
							+ SRichTextBlock::ImageDecorator()
						]
					]
				]
			]
		];
	}

	bool SContentBrowserSourceTreeArea::IsExpanded() const
	{
		return ExpandableArea->IsExpanded();
	}

	void SContentBrowserSourceTreeArea::SetExpanded(bool bInExpanded)
	{
		ExpandableArea->SetExpanded(bInExpanded);
	}

	bool SContentBrowserSourceTreeArea::IsEmpty() const
	{
		return bIsEmpty.Get();
	}

	void SContentBrowserSourceTreeArea::SaveSettings(const FName& InInstanceName) const
	{
		static const FString SettingsIniSection = SContentBrowser::SettingsIniSection;
		const FString& SettingsString = InInstanceName.ToString();
		const FString& IdString = Id.ToString();

		GConfig->SetBool(*SettingsIniSection, *(SettingsString + TEXT(".") + IdString + TEXT("AreaExpanded")), IsExpanded(), GEditorPerProjectIni);

		if (Search.IsValid())
		{
			GConfig->SetBool(*SettingsIniSection, *(SettingsString + TEXT(".") + IdString + TEXT("SearchAreaExpanded")), SearchToggleButton->IsExpanded(), GEditorPerProjectIni);
		}
	}

	void SContentBrowserSourceTreeArea::LoadSettings(const FName& InInstanceName)
	{
		static const FString SettingsIniSection = SContentBrowser::SettingsIniSection;
		const FString& SettingsString = InInstanceName.ToString();
		const FString& IdString = Id.ToString();

		bool bAreaExpanded = false;
		GConfig->GetBool(*SettingsIniSection, *(SettingsString + TEXT(".") + IdString + TEXT("AreaExpanded")), bAreaExpanded, GEditorPerProjectIni);
		SetExpanded(bAreaExpanded);

		if (Search.IsValid())
		{
			bool bSearchAreaExpanded = false;
			GConfig->GetBool(*SettingsIniSection, *(SettingsString + TEXT(".") + IdString + TEXT("SearchAreaExpanded")), bSearchAreaExpanded, GEditorPerProjectIni);
			SearchToggleButton->SetExpanded(bSearchAreaExpanded);
		}
	}

	TSharedPtr<SSearchToggleButton> SContentBrowserSourceTreeArea::GetSearchToggleButton() const
	{
		return SearchToggleButton;
	}

	EVisibility SContentBrowserSourceTreeArea::GetHeaderSearchActionVisibility() const
	{
		return EVisibility::Visible;
	}

	void SContentBrowserSourceTreeArea::OnAreaExpansionChanged(bool bInIsExpanded)
	{
		if (SearchToggleButton.IsValid() && !bInIsExpanded)
		{
			SearchToggleButton->SetExpanded(false);
		}

		OnExpansionChanged.ExecuteIfBound(bInIsExpanded);
	}

	END_SLATE_FUNCTION_BUILD_OPTIMIZATION
}

#undef LOCTEXT_NAMESPACE
