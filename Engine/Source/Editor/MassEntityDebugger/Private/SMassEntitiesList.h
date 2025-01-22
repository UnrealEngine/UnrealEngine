// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Widgets/SCompoundWidget.h"
#include "MassDebugger.h"
#include "MassDebuggerModel.h"

class IPropertyHandle;
class IPropertyRowGenerator;
class FStructOnScope;
class SGridPanel;
class SBox;
class SScrollBar;
class SHorizontalBox;
class SVerticalBox;

class SMassEntitiesList : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SMassEntitiesList){}
		SLATE_ARGUMENT(TArray<FMassEntityHandle>, Entities)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FMassDebuggerModel> InDebuggerModel);
	void SetEntities(const TArray<FMassEntityHandle>& InEntities);
	void RefreshEntityData();
protected:

	struct FFragmentColumn
	{
		int32 ColumnNum;
		const UScriptStruct* StructType = nullptr;
		struct FPropertyColumn
		{
			int32 ColumnNum;
			const FProperty* Property = nullptr;
		};
		TArray<FPropertyColumn> PropertyColumns;
	};

	struct FGridRow
	{
		struct FFragmentInfo
		{
			const UScriptStruct* StructType = nullptr;
			TSharedPtr<IPropertyRowGenerator> PropertyRowGenerator;

			// this is a snapshot copy of the actual mass fragment data
			TSharedPtr<FStructOnScope> StructData;
		};
		
		TArray<FFragmentInfo> FragmentInfo;
		FMassEntityHandle Entity;
		bool bDirty = true;
	};

	static const int32 NumHeaderRows = 2;
	static const int32 NumGridRowsDrawn = 32;
	TArray<FGridRow> GridRows;
	TArray<FFragmentColumn> GridColumns;

	int32 TopIndex;
	void BuildGrid();
	void PopulateEntityData();
	void PopulateGridColumns();
	void PopulateRow(const FMassEntityManager& EntityManager, int RowIndex);
	void PrepareRowData();
	void FillGridRow(int Row);
	FFragmentColumn* GetFragmentColumn(const UScriptStruct* StructType);
	void SetTopIndex(int32 NewTopIndex);

	void AddPropertyRecursive(TSharedPtr<SHorizontalBox> HBox, TSharedPtr<SVerticalBox> VBox, TSharedPtr<IPropertyHandle> Prop, bool bShowName = false);
	TArray<FName> AvailableFragmentNames;
	TArray<FName> SelectedFragmentNames;
	TArray<const UScriptStruct*> SelectedFragmentTypes;
	TSharedPtr<SWidget> FragmentSelectMenu;
	FReply OnClearAllSelectedFragmentsClicked();

	TSharedPtr<SGridPanel> EntityGrid;
	TSharedPtr<SBox> FragmentSelectBox;

	void OnFragmentCheckStateChanged(ECheckBoxState NewState, FName FragmentName);
	ECheckBoxState GetFragmentCheckState(FName FragmentName) const;
	void CreateFragmentSelectDropdown();
	TSharedPtr<FMassDebuggerModel> DebuggerModel;
	
	TSharedPtr<SScrollBar> EntityScroll;
	void OnUserScrolled(float InScrollOffsetFraction);
};
