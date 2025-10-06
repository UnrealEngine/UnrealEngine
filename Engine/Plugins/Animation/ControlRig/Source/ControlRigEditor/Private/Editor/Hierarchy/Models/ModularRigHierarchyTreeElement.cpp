// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularRigHierarchyTreeElement.h"

#include "Editor/Hierarchy/Views/SModularRigTreeView.h"
#include "ModularRig.h"

TMap<FSoftObjectPath, TSharedPtr<FSlateBrush>> FModularRigTreeElement::IconPathToBrush;

TArray<TStrongObjectPtr<UTexture2D>> FModularRigTreeElement::Icons;

FModularRigTreeElement::FModularRigTreeElement(const FString& InKey, TWeakPtr<SModularRigTreeView> InTreeView, bool bInIsPrimary)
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

void FModularRigTreeElement::RefreshDisplaySettings(const UModularRig* InModularRig)
{
	const TPair<const FSlateBrush*, FSlateColor> Result = GetBrushAndColor(InModularRig);

	IconBrush = Result.Key;
	IconColor = Result.Value;
	TextColor = FSlateColor::UseForeground();
}

TSharedRef<ITableRow> FModularRigTreeElement::MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable, TSharedRef<FModularRigTreeElement> InRigTreeElement, TSharedPtr<SModularRigTreeView> InTreeView, bool bPinned)
{
	return SNew(SModularRigModelItem, InOwnerTable, InRigTreeElement, InTreeView, bPinned);
}

void FModularRigTreeElement::RequestRename()
{
	OnRenameRequested.ExecuteIfBound();
}
