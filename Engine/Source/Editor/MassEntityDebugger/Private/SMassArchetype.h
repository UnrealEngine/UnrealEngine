// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Widgets/SCompoundWidget.h"
#include "SMassBitSet.h"

struct FMassDebuggerArchetypeData;
struct FMassEntityHandle;
struct FMassDebuggerModel;

class SMassArchetype : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SMassArchetype){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedPtr<FMassDebuggerArchetypeData> InArchetypeData, TSharedPtr<FMassDebuggerArchetypeData> InBaseArchetypeData, const EMassBitSetDiffPrune Prune, TSharedRef<FMassDebuggerModel> InDebuggerModel);

protected:
	TSharedPtr<FMassDebuggerArchetypeData> ArchetypeData;
	void OnEntitySelected(TSharedPtr<FMassEntityHandle> SelectedItem, ESelectInfo::Type SelectInfo);
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FMassEntityHandle> InItem, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedPtr<FMassDebuggerModel> DebuggerModel;
	TArray<TSharedPtr<FMassEntityHandle>> EntityHandles;
	bool bBitSetsVisible = true;
	bool bEntitiesVisible = true;
};
