// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SEditorSysConfigAssistantFeatureGrid.h"

#include "DataStorage/Features.h"
#include "EditorSysConfigColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformWrapPanel.h"
#include "Widgets/SEditorSysConfigAssistantFeatureCard.h"

#define LOCTEXT_NAMESPACE "SEditorSysConfigAssistantFeatureGrid"

SEditorSysConfigAssistantFeatureGrid::~SEditorSysConfigAssistantFeatureGrid()
{
	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		DataStorage->UnregisterQuery(EnumerateRowsQuery);
		DataStorage->UnregisterQuery(RowAddedQuery);
		DataStorage->UnregisterQuery(RowRemovedQuery);
	}
}

void SEditorSysConfigAssistantFeatureGrid::Construct(const FArguments& InArgs)
{
	SetCanTick(false);
	bHasCustomPrepass = true;

	OnApplySysConfigChange = InArgs._OnApplySysConfigChange;
	OnRefreshSysConfigFeature = InArgs._OnRefreshSysConfigFeature;
	OnIgnoreSysConfigFeature = InArgs._OnIgnoreSysConfigFeature;
	OnRestoreSysConfigFeature = InArgs._OnRestoreSysConfigFeature;

	ChildSlot
	[
		// Recessed page behind the cards
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
		.Padding(0.f)
		[
			SNew(SScrollBox)

			+ SScrollBox::Slot()
			.Padding(8.f)
			[
				SAssignNew(CardPanel, SUniformWrapPanel)
				.SlotPadding(FMargin(12.f))
				// Min and max are equal on purpose. That fixes the column count at floor(width / 500), and HAlign_Fill
				// then stretches each column to fill the width, so cards reflow and resize as the panel grows.
				.MinDesiredSlotWidth(500.f)
				.MaxDesiredSlotWidth(500.f)
				.HAlign(HAlign_Fill)
			]
		]
	];

	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		EnumerateRowsQuery = DataStorage->RegisterQuery(
			Select()
				.ReadOnly<FEditorSysConfigFeatureDataColumn>()
			.Where()
			.Compile());

		RowAddedQuery = DataStorage->RegisterQuery(
			Select(
				TEXT("System config feature row added"),
				FObserver::OnAdd<FEditorSysConfigFeatureDataColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bCardsNeedRebuild = true;
					Invalidate(EInvalidateWidgetReason::Prepass);
				})
			.Compile());

		RowRemovedQuery = DataStorage->RegisterQuery(
			Select(
				TEXT("System config feature row removed"),
				FObserver::OnRemove<FEditorSysConfigFeatureDataColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
				{
					bCardsNeedRebuild = true;
					Invalidate(EInvalidateWidgetReason::Prepass);
				})
			.Compile());
	}

	RebuildCards();
}

bool SEditorSysConfigAssistantFeatureGrid::CustomPrepass(float LayoutScaleMultiplier)
{
	// Rebuilding in Prepass integrates the new cards the same frame, not one frame late as a Tick would.
	if (bCardsNeedRebuild)
	{
		bCardsNeedRebuild = false;
		RebuildCards();
	}

	return true;
}

void SEditorSysConfigAssistantFeatureGrid::RebuildCards()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (!CardPanel.IsValid())
	{
		return;
	}

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage || EnumerateRowsQuery == InvalidQueryHandle)
	{
		return;
	}

	TArray<RowHandle> FeatureRows;
	DataStorage->RunQuery(EnumerateRowsQuery, CreateDirectQueryCallbackBinding(
		[&FeatureRows](IDirectQueryContext& Context, RowHandle Row)
		{
			FeatureRows.Add(Row);
		}));

	// TEDS enumerates rows in storage order, so sort by title to keep the card layout stable.
	FeatureRows.Sort([DataStorage](const RowHandle A, const RowHandle B)
	{
		const FEditorSysConfigFeatureDataColumn* DataA = DataStorage->GetColumn<FEditorSysConfigFeatureDataColumn>(A);
		const FEditorSysConfigFeatureDataColumn* DataB = DataStorage->GetColumn<FEditorSysConfigFeatureDataColumn>(B);
		const FText NameA = DataA ? DataA->DisplayName : FText::GetEmpty();
		const FText NameB = DataB ? DataB->DisplayName : FText::GetEmpty();
		return NameA.CompareToCaseIgnored(NameB) < 0;
	});

	CardPanel->ClearChildren();

	for (const RowHandle FeatureRow : FeatureRows)
	{
		const FEditorSysConfigFeatureDataColumn* Data = DataStorage->GetColumn<FEditorSysConfigFeatureDataColumn>(FeatureRow);
		const FGuid Version = Data ? Data->FeatureVersion : FGuid();

		CardPanel->AddSlot()
		[
			SNew(SEditorSysConfigAssistantFeatureCard)
			.FeatureRow(FeatureRow)
			.OnFix(FSimpleDelegate::CreateSPLambda(this, [this, Version]()
			{
				OnApplySysConfigChange.ExecuteIfBound(Version);
			}))
			.OnRefresh(FSimpleDelegate::CreateSPLambda(this, [this, Version]()
			{
				OnRefreshSysConfigFeature.ExecuteIfBound(Version);
			}))
			.OnIgnore(FSimpleDelegate::CreateSPLambda(this, [this, Version]()
			{
				OnIgnoreSysConfigFeature.ExecuteIfBound(Version);
			}))
			.OnRestore(FSimpleDelegate::CreateSPLambda(this, [this, Version]()
			{
				OnRestoreSysConfigFeature.ExecuteIfBound(Version);
			}))
		];
	}
}

#undef LOCTEXT_NAMESPACE
