// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Retargeter/IKRetargeter.h"
#include "Widgets/SCompoundWidget.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/SharedPointer.h"
#include "Misc/NotifyHook.h"
#include "Widgets/Views/SListView.h"

class FIKRetargetEditorController;
class FUICommandList;
class IStructureDetailsView;

struct FVariableRow
{
	FName PropertyName;

	// bound by the row's name widget, so the Rename command (F2) can start editing it
	FSimpleDelegate OnRenameRequested;
};

class SIKRetargetVariablesEditor : public SCompoundWidget, public FNotifyHook
{
public:
	SLATE_BEGIN_ARGS(SIKRetargetVariablesEditor) {}
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs, TSharedRef<FIKRetargetEditorController> InEditorController);

	// FNotifyHook Interface
	virtual void NotifyPreChange(FProperty* PropertyAboutToChange) override;
	virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	// END FNotifyHook Interface

	void RefreshList();

	// SWidget interface
	virtual FReply OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	// END SWidget interface

private:

	void BindCommands();
	void RenameSelectedVariable() const;
	bool HasOneSelectedVariable() const;
	bool VerifyVariableName(const FName InVariableName, const FText& InText, FText& OutError) const;

	UIKRetargeter* GetAsset() const;
	TSharedRef<ITableRow> OnGenerateVariableRow(TSharedPtr<FVariableRow> InItem, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<SWidget> MakeTypeSelectorForVariable(TSharedPtr<FVariableRow> InRow) const;
	TSharedRef<SWidget> MakeValueWidgetForVariable(TSharedPtr<FVariableRow> InRow);
	
	TArray<TSharedPtr<FVariableRow>> VariableRows;
	TSharedPtr<SListView<TSharedPtr<FVariableRow>>> VariablesListView;
	TWeakPtr<FIKRetargetEditorController> EditorController;
	TSharedPtr<FUICommandList> CommandList;
};