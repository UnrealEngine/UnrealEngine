// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/Models/ModularRigHierarchyTreeElement.h"
#include "Editor/Hierarchy/ModularRigHierarchyTreeDelegates.h"
#include "Internationalization/Text.h"
#include "Rigs/RigHierarchyDefines.h"
#include "Widgets/Views/STableRow.h"

class SRigHierarchySearchableTreeView;

class SModularRigHierarchyTreeItem : public SMultiColumnTableRow<TSharedPtr<FModularRigHierarchyTreeElement>>
{
public:

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, TSharedRef<FModularRigHierarchyTreeElement> InRigTreeElement, TSharedPtr<SModularRigTreeView> InTreeView, bool bPinned);
	bool OnConnectorTargetChanged(TArray<FRigElementKey> InTargets, const FRigElementKey InConnectorKey);

	void OnNameCommitted(const FText& InText, ETextCommit::Type InCommitType) const;
	bool OnVerifyNameChanged(const FText& InText, FText& OutErrorMessage);

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

private:
	TWeakPtr<FModularRigHierarchyTreeElement> WeakRigTreeElement;
	FModularRigHierarchyTreeDelegates Delegates;
	TSharedPtr<SRigHierarchySearchableTreeView> ConnectorComboBox;
	TSharedPtr<SButton> ResetConnectorButton;
	TSharedPtr<SButton> UseSelectedButton;
	TSharedPtr<SButton> SelectElementButton;
	FRigElementKey ConnectorKey;
	TOptional<FModularRigResolveResult> ConnectorMatches;

	FText GetName(bool bUseShortName) const;
	FText GetItemTooltip() const;
	TArray<FRigElementKey> GetTargetKeys() const;

	friend class SModularRigTreeView;
};
