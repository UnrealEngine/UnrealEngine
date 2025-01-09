// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMassArchetype.h"
#include "MassDebuggerModel.h"
#include "MassEntityTypes.h"
#include "SMassBitSet.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "SMassDebugger"

//----------------------------------------------------------------------//
// SMassArchetype
//----------------------------------------------------------------------//
void SMassArchetype::Construct(const FArguments& InArgs, TSharedPtr<FMassDebuggerArchetypeData> InArchetypeData, TSharedPtr<FMassDebuggerArchetypeData> InBaseArchetypeData
	, const EMassBitSetDiffPrune Prune, TSharedRef<FMassDebuggerModel> InDebuggerModel)
{
	if (!InArchetypeData)
	{
		return;
	}

	ArchetypeData = InArchetypeData;
	DebuggerModel = InDebuggerModel;

	// limit the number of entities shown to avoid perf issues
	// @todo replace this temp fix with virtualized scrolling of the entire entity list (and filtering)
	constexpr int MaxEntitiesToDisplay = 1000;
	const int EntityDisplayCount = FMath::Min(ArchetypeData->EntityHandles.Num(), MaxEntitiesToDisplay);
	EntityHandles.Reserve(EntityDisplayCount);
	for (int i = 0; i < EntityDisplayCount; i++)
	{
		EntityHandles.Add(MakeShared<FMassEntityHandle>(ArchetypeData->EntityHandles[i]));
	}

	const FMassDebuggerArchetypeData* BaseArchetypeDebugData = InBaseArchetypeData.Get();
	const FMassDebuggerArchetypeData& ArchetypeDebugData = *InArchetypeData.Get();

	if (BaseArchetypeDebugData == &ArchetypeDebugData)
	{
		BaseArchetypeDebugData = nullptr;
	}

	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
	const TArray<FText> LabelBits = {
		LOCTEXT("MassArchetypeLabel", "Archetype")
		, InArchetypeData->LabelLong
	};

	Box->AddSlot()
		.AutoHeight()
		.Padding(0, 4)
		[
			SNew(STextBlock)
				.Text(InArchetypeData->HashLabel)
				.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
		];

	FText ArchetypeDescription = FText::Format(LOCTEXT("ArchetypeDescrption", "EntitiesCount: {0}\
		\nBytesPerEntity: {1}\
		\nEntitiesCountPerChunk: {2}\
		\nChunksCount: {3}\
		\nAllocated memory: {4}\
		\nWasted memory : {5} ({6}%)")
		, FText::AsNumber(ArchetypeDebugData.ArchetypeStats.EntitiesCount)
		, FText::AsMemory(ArchetypeDebugData.ArchetypeStats.BytesPerEntity)
		, FText::AsNumber(ArchetypeDebugData.ArchetypeStats.EntitiesCountPerChunk)
		, FText::AsNumber(ArchetypeDebugData.ArchetypeStats.ChunksCount)
		, FText::AsMemory(ArchetypeDebugData.ArchetypeStats.AllocatedSize)
		, FText::AsMemory(ArchetypeDebugData.ArchetypeStats.WastedEntityMemory)
		, FText::AsNumber(float(ArchetypeDebugData.ArchetypeStats.WastedEntityMemory) * 100.f / ArchetypeDebugData.ArchetypeStats.AllocatedSize)
	);

	Box->AddSlot()
		.AutoHeight()
		.Padding(0, 4)
		[
			SNew(STextBlock)
				.Text(ArchetypeDescription)
		];

	if (ArchetypeDebugData.ArchetypeStats.EntitiesCount != 0 && ArchetypeDebugData.ArchetypeStats.ChunksCount != 0)
	{
		const float AverageEntitiesPerChunkActual = float(ArchetypeDebugData.ArchetypeStats.EntitiesCount) / ArchetypeDebugData.ArchetypeStats.ChunksCount;
		FText DerivedArchetypeDescription = FText::Format(LOCTEXT("ArchetypeDescrptionAux", "Actual average Entities per Chunk: {0}\nChunk occupancy: {1}")
			, FText::AsNumber(AverageEntitiesPerChunkActual)
			, FText::AsNumber(AverageEntitiesPerChunkActual / ArchetypeDebugData.ArchetypeStats.EntitiesCountPerChunk));

		Box->AddSlot()
			.AutoHeight()
			.Padding(0, 4)
			[
				SNew(STextBlock)
					.Text(DerivedArchetypeDescription)
			];
	}

	const FMassArchetypeCompositionDescriptor& Composition = ArchetypeData->Composition;
	const FSlateBrush* Brush = FMassDebuggerStyle::GetBrush("MassDebug.Fragment");

	if (BaseArchetypeDebugData != nullptr)
	{
		const FMassArchetypeCompositionDescriptor& ParentComposition = BaseArchetypeDebugData->Composition;

		UE::Mass::Debugger::UI::AddBitSetDiff(Box, ParentComposition.Fragments, Composition.Fragments, TEXT("Fragments"), Brush, Prune, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSetDiff(Box, ParentComposition.Tags, Composition.Tags, TEXT("Tags"), Brush, Prune, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSetDiff(Box, ParentComposition.ChunkFragments, Composition.ChunkFragments, TEXT("Chunk Fragments"), Brush, Prune, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSetDiff(Box, ParentComposition.SharedFragments, Composition.SharedFragments, TEXT("Shared Fragments"), Brush, Prune, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSetDiff(Box, ParentComposition.ConstSharedFragments, Composition.ConstSharedFragments, TEXT("Const Shared Fragments"), Brush, Prune, InDebuggerModel);
	}
	else
	{
		UE::Mass::Debugger::UI::AddBitSet(Box, Composition.Fragments, TEXT("Fragments"), Brush, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSet(Box, Composition.Tags, TEXT("Tags"), Brush, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSet(Box, Composition.ChunkFragments, TEXT("Chunk Fragments"), Brush, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSet(Box, Composition.SharedFragments, TEXT("Shared Fragments"), Brush, InDebuggerModel);
		UE::Mass::Debugger::UI::AddBitSet(Box, Composition.ConstSharedFragments, TEXT("Const Shared Fragments"), Brush, InDebuggerModel);
	}

	TSharedRef<SVerticalBox> MainBox = SNew(SVerticalBox);

	MainBox->AddSlot()
		.AutoHeight()
		.Padding(0, 4)
		[
			SNew(SButton)
				.OnClicked_Lambda([this, Box]() -> FReply
				{
					bBitSetsVisible = !bBitSetsVisible;
					Box->SetVisibility(bBitSetsVisible ? EVisibility::Visible : EVisibility::Collapsed);
					return FReply::Handled();
				})
				[
					SNew(SRichTextBlock)
					.Text(FText::Join(FText::FromString(TEXT(": ")), LabelBits))
					.DecoratorStyleSet(&FAppStyle::Get())
					.TextStyle(FAppStyle::Get(), "LargeText")
				]
		];

	MainBox->AddSlot()
		.AutoHeight()
		.Padding(0, 4)
		[
			Box
		];

	TSharedRef<SListView<TSharedPtr<FMassEntityHandle>>> ListViewWidget = SNew(SListView<TSharedPtr<FMassEntityHandle>>)
		.ListItemsSource(&EntityHandles)
		.OnGenerateRow(this, &SMassArchetype::OnGenerateRow)
		.OnSelectionChanged(this, &SMassArchetype::OnEntitySelected);

	MainBox->AddSlot()
		.AutoHeight()
		.Padding(0, 4)
		[
			SNew(SButton)
				.Text(LOCTEXT("EntityList", "Entity List"))
				.OnClicked_Lambda([this, ListViewWidget]() -> FReply
				{
					bEntitiesVisible = !bEntitiesVisible;
					ListViewWidget->SetVisibility(bEntitiesVisible ? EVisibility::Visible : EVisibility::Collapsed);
					return FReply::Handled();
				})
		];

	MainBox->AddSlot()
		.FillHeight(1.0f)
		.Padding(0, 4)
		[
			ListViewWidget
		];

	ChildSlot
		[
			SNew(SBorder)
				.Padding(5.0f)
				[
					MainBox
				]
		];
}

void SMassArchetype::OnEntitySelected(TSharedPtr<FMassEntityHandle> SelectedItem, ESelectInfo::Type SelectInfo)
{
#if WITH_MASSENTITY_DEBUG
	if (SelectedItem.IsValid() && DebuggerModel->Environment.IsValid())
	{
		FMassDebugger::SelectEntity(*(DebuggerModel->Environment->GetEntityManager()), *SelectedItem);
	}
#endif
}

TSharedRef<ITableRow> SMassArchetype::OnGenerateRow(TSharedPtr<FMassEntityHandle> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FMassEntityHandle>>, OwnerTable)
	.Content()
	[
#if WITH_MASSENTITY_DEBUG
		SNew(SButton)
		.Text(FText::FromString(InItem->DebugGetDescription()))
		.OnClicked_Lambda([this, InItem]()
		{
			if (InItem.IsValid() && DebuggerModel->Environment.IsValid())
			{
				FMassDebugger::SelectEntity(*(DebuggerModel->Environment->GetEntityManager()), *InItem);
			}
			return FReply::Handled();
		})
		.OnHovered_Lambda([this, InItem]()
		{
			if (InItem.IsValid() && DebuggerModel->Environment.IsValid())
			{
				FMassDebugger::HighlightEntity(*(DebuggerModel->Environment->GetEntityManager()), *InItem);
			}
		})
		.OnUnhovered_Lambda([this]()
		{
			if (DebuggerModel->Environment.IsValid())
			{
				FMassDebugger::HighlightEntity(*(DebuggerModel->Environment->GetEntityManager()), FMassEntityHandle());
			}
		})
#else
		SNew(STextBlock)
			.Text(LOCTEXT("MassEntityDebuggingNotEnabled", "Mass Entity Debugging Not Enabled for this configuration"))
#endif
	];
}

#undef LOCTEXT_NAMESPACE