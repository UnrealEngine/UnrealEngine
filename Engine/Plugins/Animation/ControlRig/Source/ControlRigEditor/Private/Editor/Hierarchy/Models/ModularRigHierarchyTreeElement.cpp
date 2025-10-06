// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularRigHierarchyTreeElement.h"

#include "Editor/Hierarchy/Views/SModularRigTreeView.h"
#include "ModularRig.h"

TMap<FSoftObjectPath, TSharedPtr<FSlateBrush>> FModularRigHierarchyTreeElement::IconPathToBrush;

TArray<TStrongObjectPtr<UTexture2D>> FModularRigHierarchyTreeElement::Icons;

FModularRigHierarchyTreeElement::FModularRigHierarchyTreeElement(const FString& InKey, TWeakPtr<SModularRigTreeView> InTreeView, bool bInIsPrimary)
{
	Key = InKey;
	bIsPrimary = bInIsPrimary;

	FString ModuleNameString;
	FString ConnectorNameString = Key;
	(void)FRigHierarchyModulePath(ConnectorNameString).Split(&ModuleNameString, &ConnectorNameString);
	if (bIsPrimary)
	{
		ModuleName = *Key;
		if (const UModularRig* ModularRig = InTreeView.Pin()->GetRigTreeDelegates().GetModularRig())
		{
			if (const FRigModuleInstance* Module = ModularRig->FindModule(ModuleName))
			{
				if (const UControlRig* Rig = Module->GetRig())
				{
					if (const FRigModuleConnector* PrimaryConnector = Rig->GetRigModuleSettings().FindPrimaryConnector())
					{
						ConnectorName = PrimaryConnector->Name;
					}
				}
			}
		}
	}
	else
	{
		ConnectorName = ConnectorNameString;
		ModuleName = *ModuleNameString;
	}

	ShortName = *ConnectorNameString;

	if (InTreeView.IsValid())
	{
		if (const UModularRig* ModularRig = InTreeView.Pin()->GetRigTreeDelegates().GetModularRig())
		{
			RefreshDisplaySettings(ModularRig);
		}
	}
}

void FModularRigHierarchyTreeElement::RefreshDisplaySettings(const UModularRig* InModularRig)
{
	const TPair<const FSlateBrush*, FSlateColor> Result = GetBrushAndColor(InModularRig);

	IconBrush = Result.Key;
	IconColor = Result.Value;
	TextColor = FSlateColor::UseForeground();
}

TSharedRef<ITableRow> FModularRigHierarchyTreeElement::MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable, TSharedRef<FModularRigHierarchyTreeElement> InRigTreeElement, TSharedPtr<SModularRigTreeView> InTreeView, bool bPinned)
{
	return SNew(SModularRigHierarchyTreeItem, InOwnerTable, InRigTreeElement, InTreeView, bPinned);
}

void FModularRigHierarchyTreeElement::RequestRename()
{
	OnRenameRequested.ExecuteIfBound();
}
