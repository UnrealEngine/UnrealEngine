// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicCollectionReferences.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IContentBrowserSingleton.h"
#include "Modules/ModuleManager.h"
#include "SSubsonicCollectionReferencePicker.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SubsonicCollectionReferences"

namespace UE::Subsonic::Editor
{
	namespace CollectionReferencesPrivate
	{
		// Every lookup here names its own fallback. Asked without one, the style accessors answer a
		// missing key with the style default and a log line, which reads as success and paints the
		// wrong thing.
		const FSlateBrush* CardBrush()
		{
			if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
			{
				if (const FSlateBrush* Brush = SubsonicStyle->GetOptionalBrush("SubsonicEventCollection.Card", nullptr, nullptr))
				{
					return Brush;
				}
			}
			return FAppStyle::Get().GetBrush("Brushes.Panel");
		}

		FSlateColor CollectionColor()
		{
			if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
			{
				return SubsonicStyle->GetSlateColor("SubsonicEventCollection.Color", nullptr, FSlateColor::UseForeground());
			}
			return FSlateColor::UseForeground();
		}

		// The Subsonic event collection asset icon, falling back to a generic folder icon.
		const FSlateBrush* CollectionIcon()
		{
			if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
			{
				if (const FSlateBrush* Brush = SubsonicStyle->GetOptionalBrush("SubsonicEditor.SubsonicEventCollection.Icon", nullptr, nullptr))
				{
					return Brush;
				}
			}
			return FAppStyle::Get().GetBrush("Icons.FolderClosed");
		}
	} // CollectionReferencesPrivate

	void SSubsonicCollectionReferences::Construct(const FArguments& InArgs, USubsonicEventCollection& InCollection)
	{
		OnAddCollection = InArgs._OnAddCollection;
		OnRemoveCollection = InArgs._OnRemoveCollection;
		EditedCollection = &InCollection;

		// A card's name and path are snapshots of the asset behind it, and the registry broadcast is the
		// only signal that one was renamed, moved or deleted out from under the tab.
		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr)
		{
			RegistryChangedHandle = EditorSubsystem->GetOnCollectionRegistryChangedDelegate().AddSP(this, &SSubsonicCollectionReferences::Refresh);
		}

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				BuildToolbar()
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SAssignNew(CardListView, SListView<TSharedPtr<FReferenceCard>>)
					.ListItemsSource(&VisibleCards)
					.SelectionMode(ESelectionMode::None)
					.OnGenerateRow(this, &SSubsonicCollectionReferences::OnGenerateCard)
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					.Visibility_Lambda([this]() { return VisibleCards.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					[
						SNew(SImage)
						.Image(CollectionReferencesPrivate::CollectionIcon())
						.DesiredSizeOverride(FVector2D(24.0f, 24.0f))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.0f, 6.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
						{
							// Reached only while VisibleCards is empty, per the visibility above, so a
							// non-empty card set means the search excluded all of it.
							return Cards.IsEmpty()
								? LOCTEXT("NoCollections", "No collections")
								: LOCTEXT("NoCollectionResults", "No results");
						})
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.0f, 4.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("NoCollectionsHint", "Add a collection to inherit its events and variables"))
						.TextStyle(FAppStyle::Get(), "SmallText")
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						// The invitation to add one only answers an empty tab; a search that matched
						// nothing is asking about the search.
						.Visibility_Lambda([this]() { return Cards.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					]
				]
			]
		];

		Refresh();
	}

	SSubsonicCollectionReferences::~SSubsonicCollectionReferences()
	{
		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr)
		{
			EditorSubsystem->GetOnCollectionRegistryChangedDelegate().Remove(RegistryChangedHandle);
		}
	}

	void SSubsonicCollectionReferences::ApplyFilterAndSort()
	{
		VisibleCards.Reset();
		VisibleCards.Reserve(Cards.Num());
		for (const TSharedPtr<FReferenceCard>& Card : Cards)
		{
			if (FilterText.IsEmpty() || Card->Path.GetAssetName().Contains(FilterText))
			{
				VisibleCards.Add(Card);
			}
		}

		// Two references can share an asset name from different folders, so the path breaks the tie and
		// keeps the order from shuffling between refreshes.
		VisibleCards.Sort([bAscending = bSortAscending](const TSharedPtr<FReferenceCard>& Left, const TSharedPtr<FReferenceCard>& Right)
		{
			int32 Comparison = Left->Name.CompareToCaseIgnored(Right->Name);
			if (Comparison == 0)
			{
				Comparison = Left->Path.ToString().Compare(Right->Path.ToString(), ESearchCase::IgnoreCase);
			}
			return bAscending ? Comparison < 0 : Comparison > 0;
		});

		if (CardListView.IsValid())
		{
			CardListView->RequestListRefresh();
		}
	}

	TSharedRef<SWidget> SSubsonicCollectionReferences::BuildCardMenu(TSharedPtr<FReferenceCard> Card)
	{
		FMenuBuilder MenuBuilder(true /* bShouldCloseWindowAfterMenuSelection */, nullptr);
		if (!Card.IsValid())
		{
			return MenuBuilder.MakeWidget();
		}

		const FSoftObjectPath CardPath = Card->Path;
		MenuBuilder.AddMenuEntry(
			LOCTEXT("EditCollection", "Edit Collection"),
			LOCTEXT("EditCollectionToolTip", "Opens this collection for edit"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"),
			FUIAction(FExecuteAction::CreateSP(this, &SSubsonicCollectionReferences::EditCollection, CardPath)));

		MenuBuilder.AddMenuEntry(
			LOCTEXT("LocateCollection", "Locate Collection"),
			LOCTEXT("LocateCollectionToolTip", "Select this collection in the Content Browser"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"),
			FUIAction(FExecuteAction::CreateSP(this, &SSubsonicCollectionReferences::LocateCollection, CardPath)));

		// CreateSP, not a lambda over this: the menu is hosted in the menu stack rather than in this
		// widget's ChildSlot, so it outlives the tab being closed with the card's menu still open.
		MenuBuilder.AddMenuEntry(
			LOCTEXT("RemoveCollection", "Remove Collection"),
			LOCTEXT("RemoveCollectionToolTip", "Stop inheriting this collection's events and variables"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(FExecuteAction::CreateSP(this, &SSubsonicCollectionReferences::RemoveCollection, Card->Collection)));

		return MenuBuilder.MakeWidget();
	}

	TSharedRef<SWidget> SSubsonicCollectionReferences::BuildCountWidget(FText CountText, int32 OverriddenCount) const
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(MoveTemp(CountText))
				.TextStyle(FAppStyle::Get(), "SmallText")
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("OverriddenCount", "({0} overridden)"), OverriddenCount))
				.TextStyle(FAppStyle::Get(), "SmallText")
				.ColorAndOpacity(FStyleColors::AccentBlue)
				.Visibility(OverriddenCount > 0 ? EVisibility::Visible : EVisibility::Collapsed)
			];
	}

	TSharedRef<SWidget> SSubsonicCollectionReferences::BuildSortButton()
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(FMargin(2.0f, 0.0f))
			.IsFocusable(false)
			.ToolTipText_Lambda([this]()
			{
				return bSortAscending
					? LOCTEXT("SortDescendingToolTip", "Sort collections Z to A")
					: LOCTEXT("SortAscendingToolTip", "Sort collections A to Z");
			})
			.OnClicked_Lambda([this]()
			{
				bSortAscending = !bSortAscending;
				ApplyFilterAndSort();
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image_Lambda([this]()
				{
					return FAppStyle::Get().GetBrush(bSortAscending ? "Icons.SortUp" : "Icons.SortDown");
				})
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
	}

	TSharedRef<SWidget> SSubsonicCollectionReferences::BuildToolbar()
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 4.0f, 0.0f, 4.0f)
			[
				SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton"))
				.HasDownArrow(false)
				.ContentPadding(FMargin(4.0f, 4.0f, 6.0f, 4.0f))
				.ToolTipText(LOCTEXT("AddCollectionToolTip", "Inherit the events and variables of another collection"))
				.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
				{
					USubsonicEventCollection* Collection = EditedCollection.Get();
					if (!Collection)
					{
						return SNullWidget::NullWidget;
					}

					return SNew(SSubsonicCollectionReferencePicker, *Collection)
						.OnCollectionPicked(OnAddCollection);
				})
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 2.0f, 0.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
						.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
						.ColorAndOpacity(FStyleColors::AccentGreen)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AddCollectionButtonLabel", "Add Collection"))
						.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
					]
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(6.0f, 4.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchCollectionsHint", "Search collections"))
				.OnTextChanged(this, &SSubsonicCollectionReferences::OnFilterTextChanged)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				BuildSortButton()
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 4.0f, 8.0f, 4.0f)
			[
				SNew(STextBlock)
				.Text(this, &SSubsonicCollectionReferences::GetCollectionCountText)
				.TextStyle(FAppStyle::Get(), "SmallText")
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
	}

	FText SSubsonicCollectionReferences::GetCollectionCountText() const
	{
		if (VisibleCards.Num() != Cards.Num())
		{
			return FText::Format(
				LOCTEXT("CollectionCountFiltered", "{0} of {1} {1}|plural(one=collection,other=collections)"),
				VisibleCards.Num(),
				Cards.Num());
		}

		return FText::Format(LOCTEXT("CollectionCount", "{0} {0}|plural(one=collection,other=collections)"), Cards.Num());
	}

	void SSubsonicCollectionReferences::EditCollection(FSoftObjectPath Path) const
	{
		const IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		const FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(Path);
		if (AssetData.IsValid())
		{
			if (const TObjectPtr<UAssetEditorSubsystem> AssetSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr)
			{
				if (UObject* Asset = AssetData.GetAsset())
				{
					AssetSubsystem->OpenEditorForAsset(Asset);
				}
			}
		}
	}

	void SSubsonicCollectionReferences::LocateCollection(FSoftObjectPath Path) const
	{
		const IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		const FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(Path);
		if (AssetData.IsValid())
		{
			FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
			ContentBrowserModule.Get().SyncBrowserToAssets(TArray<FAssetData>({ AssetData }));
		}
	}

	void SSubsonicCollectionReferences::OnFilterTextChanged(const FText& InText)
	{
		FilterText = InText.ToString();
		ApplyFilterAndSort();
	}

	TSharedRef<ITableRow> SSubsonicCollectionReferences::OnGenerateCard(TSharedPtr<FReferenceCard> Card, const TSharedRef<STableViewBase>& OwnerTable)
	{
		TSharedRef<STableRow<TSharedPtr<FReferenceCard>>> Row = SNew(STableRow<TSharedPtr<FReferenceCard>>, OwnerTable)
			.ShowSelection(false)
			.Padding(FMargin(4.0f, 4.0f, 4.0f, 0.0f));

		if (!Card.IsValid())
		{
			return Row;
		}

		Row->SetToolTipText(FText::FromString(Card->Path.ToString()));
		Row->SetContent(
			SNew(SBorder)
			.BorderImage(CollectionReferencesPrivate::CardBrush())
			.Padding(FMargin(8.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SImage)
					.Image(CollectionReferencesPrivate::CollectionIcon())
					.DesiredSizeOverride(FVector2D(32.0f, 32.0f))
					.ColorAndOpacity(CollectionReferencesPrivate::CollectionColor())
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(Card->Name)
						.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f, 0.0f, 0.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							BuildCountWidget(
								FText::Format(LOCTEXT("CardEventCount", "{0} {0}|plural(one=event,other=events)"), Card->EventCount),
								Card->OverriddenEventCount)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(12.0f, 0.0f, 0.0f, 0.0f)
						[
							BuildCountWidget(
								FText::Format(LOCTEXT("CardParameterCount", "{0} {0}|plural(one=variable,other=variables)"), Card->ParameterCount),
								Card->OverriddenParameterCount)
						]
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SComboButton)
					.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
					.HasDownArrow(false)
					.ContentPadding(0)
					.ForegroundColor(FSlateColor::UseForeground())
					.ToolTipText(LOCTEXT("CollectionOptionsToolTip", "Collection reference options"))
					.OnGetMenuContent(this, &SSubsonicCollectionReferences::BuildCardMenu, Card)
					.ButtonContent()
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.EllipsisVerticalNarrow"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]);

		return Row;
	}

	void SSubsonicCollectionReferences::RebuildCards()
	{
		Cards.Reset();

		const USubsonicEventCollection* Collection = EditedCollection.Get();
		if (!Collection)
		{
			return;
		}

		const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
		Definition.IterateReferencedCollectionObjects([this, &Definition](UObject& ReferenceObject)
		{
			USubsonicEventCollection* Reference = Cast<USubsonicEventCollection>(&ReferenceObject);
			if (!Reference)
			{
				return;
			}

			const Core::FSubsonicEventCollectionDefinition& ReferenceDefinition = Reference->GetDefinition();
			const FSubsonicParameterStore& ReferenceParameters = ReferenceDefinition.GetParameters();

			TSharedRef<FReferenceCard> Card = MakeShared<FReferenceCard>();
			Card->Collection = Reference;
			Card->Path = FSoftObjectPath(Reference);
			Card->Name = FText::FromString(Card->Path.GetAssetName());
			Card->EventCount = ReferenceDefinition.GetEvents().Num();
			Card->ParameterCount = 0;
			ReferenceParameters.ForEachParameter([&Card](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess)
			{
				Card->ParameterCount += Core::DataStoreNames::IsAudioHandleParameter(Desc) ? 0 : 1;
			});

			// A card describes one collection, so both numbers on it measure that collection's own
			// content: how many entries it authors, and how many of those the edited collection shadows.
			// Names reaching the edited collection through that reference's own ancestors belong to
			// collections that are not direct references and have no card to be counted on.
			for (const TPair<FName, Core::FSubsonicEvent>& EventPair : Definition.GetEvents())
			{
				if (ReferenceDefinition.GetEvents().Contains(EventPair.Key))
				{
					++Card->OverriddenEventCount;
				}
			}

			// Audio handles on either side are left out, as the card's parameter count leaves them out.
			Definition.GetParameters().ForEachParameter([&Card, &ReferenceParameters](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess)
			{
				const FPropertyBagPropertyDesc* ReferenceDesc = ReferenceParameters.FindPropertyDescByName(Desc.Name);
				if (ReferenceDesc && !Core::DataStoreNames::IsAudioHandleParameter(*ReferenceDesc) && !Core::DataStoreNames::IsAudioHandleParameter(Desc))
				{
					++Card->OverriddenParameterCount;
				}
			});

			Cards.Add(MoveTemp(Card));
		});
	}

	void SSubsonicCollectionReferences::Refresh()
	{
		RebuildCards();
		ApplyFilterAndSort();
	}

	void SSubsonicCollectionReferences::RemoveCollection(TWeakObjectPtr<USubsonicEventCollection> Reference) const
	{
		if (USubsonicEventCollection* ReferencedCollection = Reference.Get())
		{
			OnRemoveCollection.ExecuteIfBound(*ReferencedCollection);
		}
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
