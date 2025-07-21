// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SSequenceValidatorQueue.h"

#include "AssetThumbnail.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "SequenceValidatorStyle.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "Validation/SequenceValidator.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SSequenceValidatorQueue"

namespace UE::Sequencer
{

class SSequenceValidatorQueueEntry : public STableRow<UMovieSceneSequence*>
{
public:

	SLATE_BEGIN_ARGS(SSequenceValidatorQueueEntry)
	{}
		SLATE_ARGUMENT(TWeakObjectPtr<UMovieSceneSequence>, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable);

private:

	const FSlateBrush* GetThumbnailBorder() const;
	FText GetSequenceName() const;

private:

	TWeakObjectPtr<UMovieSceneSequence> WeakItem;

	TSharedPtr<FAssetThumbnail> AssetThumbnail;
	TSharedPtr<SBorder> ThumbnailBorder;
};

void SSequenceValidatorQueueEntry::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
{
	using FSuperRowType = STableRow<UMovieSceneSequence*>;

	WeakItem = InArgs._Item;

	FIntPoint ThumbnailSize(48, 48);
	TSharedPtr<FAssetThumbnailPool> ThumbnailPool = UThumbnailManager::Get().GetSharedThumbnailPool();

	FAssetData AssetData(WeakItem.Get());
	AssetThumbnail = MakeShared<FAssetThumbnail>(AssetData, ThumbnailSize.X, ThumbnailSize.Y, ThumbnailPool);
	FAssetThumbnailConfig AssetThumbnailConfig;

	ChildSlot
	.Padding(0, 3, 5, 0)
	.VAlign(VAlign_Center)
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SBorder)
			.Padding(0, 0, 4, 4)
			.Visibility(EVisibility::SelfHitTestInvisible)
			.BorderImage(FAppStyle::Get().GetBrush("PropertyEditor.AssetTileItem.DropShadow"))
			[
				SNew(SOverlay)
				+SOverlay::Slot()
				.Padding(1.0f)
				[
					SAssignNew(ThumbnailBorder, SBorder)
					.Padding(0)
					.BorderImage(FStyleDefaults::GetNoBrush())
					[
						SNew(SBox)
						.WidthOverride(ThumbnailSize.X)
						.HeightOverride(ThumbnailSize.Y)
						[
							AssetThumbnail->MakeThumbnailWidget(AssetThumbnailConfig)
						]
					]
				]
				+SOverlay::Slot()
				[
					SNew(SImage)
					.Image(this, &SSequenceValidatorQueueEntry::GetThumbnailBorder)
					.Visibility(EVisibility::SelfHitTestInvisible)
				]
			]
		]
		+SHorizontalBox::Slot()
		.Padding(8, 4, 4, 4)
		.FillWidth(1.f)
		[
			SNew(STextBlock)
			.Text(this, &SSequenceValidatorQueueEntry::GetSequenceName)
		]
	];

	FSuperRowType::ConstructInternal(
		FSuperRowType::FArguments(),
		OwnerTable);
}

const FSlateBrush* SSequenceValidatorQueueEntry::GetThumbnailBorder() const
{
	static const FName HoveredBorderName("PropertyEditor.AssetThumbnailBorderHovered");
	static const FName RegularBorderName("PropertyEditor.AssetThumbnailBorder");

	return ThumbnailBorder->IsHovered() ? FAppStyle::Get().GetBrush(HoveredBorderName) : FAppStyle::Get().GetBrush(RegularBorderName);
}

FText SSequenceValidatorQueueEntry::GetSequenceName() const
{
	if (UMovieSceneSequence* Item = WeakItem.Get())
	{
		return Item->GetDisplayName();
	}
	return FText::GetEmpty();
}

void SSequenceValidatorQueue::Construct(const FArguments& InArgs)
{
	Validator = InArgs._Validator;

	TSharedRef<FSequenceValidatorStyle> ValidatorStyle = FSequenceValidatorStyle::Get();

	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Margin(4.f)
			.Text(LOCTEXT("QueueTitle", "Queue"))
			.TextStyle(ValidatorStyle, "SequenceValidator.PanelTitleText")
		]
		+SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(ListView, SListView<UMovieSceneSequence*>)
			.ListItemsSource(&ItemSource)
			.OnGenerateRow(this, &SSequenceValidatorQueue::OnListGenerateItemRow)
		]
	];
}

TSharedRef<ITableRow> SSequenceValidatorQueue::OnListGenerateItemRow(UMovieSceneSequence* Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SSequenceValidatorQueueEntry, OwnerTable)
		.Item(Item);
}

void SSequenceValidatorQueue::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	
	if (bUpdateItemSource)
	{
		bUpdateItemSource = false;

		UpdateItemSource();

		ListView->RequestListRefresh();
	}
}

void SSequenceValidatorQueue::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	SCompoundWidget::OnDragEnter(MyGeometry, DragDropEvent);
}

FReply SSequenceValidatorQueue::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	TArray<UMovieSceneSequence*> DroppedSequences;

	if (TSharedPtr<FAssetDragDropOp> AssetDragDropOp = DragDropEvent.GetOperationAs<FAssetDragDropOp>())
	{
		const TArray<FAssetData>& Assets = AssetDragDropOp->GetAssets();
		for (const FAssetData& Asset : Assets)
		{
			const UClass* AssetClass = Asset.GetClass();
			if (AssetClass && AssetClass->IsChildOf<UMovieSceneSequence>())
			{
				if (UMovieSceneSequence* Sequence = Cast<UMovieSceneSequence>(Asset.GetAsset()))
				{
					DroppedSequences.Add(Sequence);
				}
			}
		}
	}

	if (!DroppedSequences.IsEmpty())
	{
		Validator->Queue(DroppedSequences);
		RequestListRefresh();

		return FReply::Handled();
	}

	return SCompoundWidget::OnDrop(MyGeometry, DragDropEvent);
}

void SSequenceValidatorQueue::RequestListRefresh()
{
	bUpdateItemSource = true;
}

void SSequenceValidatorQueue::UpdateItemSource()
{
	ItemSource.Reset();

	for (UMovieSceneSequence* Sequence : Validator->GetQueue())
	{
		ItemSource.Add(Sequence);
	}
}

}  // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE

