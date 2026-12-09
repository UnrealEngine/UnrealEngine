// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Graph/SModifierCollectionsHeader.h"

#include "ScopedTransaction.h"
#include "Graph/Nodes/MovieGraphModifierNode.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Graph/SMovieGraphCollectionPicker.h"

#define LOCTEXT_NAMESPACE "MovieGraphModifierCollectionsHeader"

void SMovieGraphCollectionsHeaderWidget::Construct(const FArguments& InArgs)
{
	const TWeakInterfacePtr<IMovieGraphModifierNodeInterface> WeakModifierInterface = InArgs._WeakModifierInterface.Get();
	WeakCollectionsOwner = InArgs._CollectionsOwner.IsValid() ? InArgs._CollectionsOwner : TWeakObjectPtr<const UObject>(WeakModifierInterface.GetObject());
	OnCollectionPicked = InArgs._OnCollectionPicked;

	OnGetCollections = InArgs._OnGetCollections;
	if (!OnGetCollections.IsBound() && WeakModifierInterface.IsValid())
	{
		OnGetCollections.BindLambda([WeakModifierInterface]()
		{
			return WeakModifierInterface.IsValid() ? WeakModifierInterface.Get()->GetAllCollections() : TArray<FName>();
		});
	}

	OnAddCollection = InArgs._OnAddCollection;
	if (!OnAddCollection.IsBound() && WeakModifierInterface.IsValid())
	{
		OnAddCollection.BindLambda([WeakModifierInterface](const FName InCollectionName)
		{
			if (WeakModifierInterface.IsValid())
			{
				WeakModifierInterface.Get()->AddCollection(InCollectionName);
			}
		});
	}

	AddCollectionTransactionText = InArgs._AddCollectionTransactionText.IsEmpty()
		? LOCTEXT("AddCollectionToModifier", "Add Collection to Modifier")
		: InArgs._AddCollectionTransactionText;

	const FText AddCollectionToolTipText = InArgs._AddCollectionToolTipText.IsEmpty()
		? LOCTEXT("AddCollectionToModifierTooltip", "Add a collection that will be affected by the configured modifiers.")
		: InArgs._AddCollectionToolTipText;

	// Generate a (multi-layered) icon for the "Add" menu
	const TSharedRef<SLayeredImage> AddIcon =
		SNew(SLayeredImage)
		.ColorAndOpacity(FSlateColor::UseForeground())
		.Image(FAppStyle::GetBrush("LevelEditor.OpenAddContent.Background"));
	AddIcon->AddLayer(FAppStyle::GetBrush("LevelEditor.OpenAddContent.Overlay"));

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("CollectionsHeaderText", "Collections"))
			.Font(FAppStyle::Get().GetFontStyle("DetailsView.CategoryFontStyle"))
		]

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(5.f, 0, 0, 0)
		[
			SNew(SComboButton)
			.ToolTipText(AddCollectionToolTipText)
			.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
			.ContentPadding(0)
			.HasDownArrow(false)
			.OnGetMenuContent_Lambda([this]()
			{
				const UObject* CollectionsOwner = WeakCollectionsOwner.Get();
				
				return
					SNew(SMovieGraphCollectionPicker)
					.Graph(IsValid(CollectionsOwner) ? CollectionsOwner->GetTypedOuter<UMovieGraphConfig>() : nullptr)
					.OnFilter_Lambda([this](const FName CollectionName)
					{
						if (OnGetCollections.IsBound())
						{
							return !OnGetCollections.Execute().Contains(CollectionName);
						}

						return false;
					})
					.OnCollectionPicked_Lambda([this](const FName PickedCollectionName)
					{
						if (OnAddCollection.IsBound())
						{
							const FScopedTransaction Transaction(AddCollectionTransactionText);
							
							OnAddCollection.Execute(PickedCollectionName);

							if (OnCollectionPicked.IsBound())
							{
								OnCollectionPicked.Execute(PickedCollectionName);
							}
						}
					});
			})
			.ButtonContent()
			[
				SNew(SBox)
				.WidthOverride(16)
				.HeightOverride(16)
				[
					AddIcon
				]
			]
		]
	];
}

#undef LOCTEXT_NAMESPACE
