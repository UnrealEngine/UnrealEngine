// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularRigHierarchyTreeDelegates.h"

const UModularRig* FModularRigHierarchyTreeDelegates::GetModularRig() const
{
	if (OnGetModularRig.IsBound())
	{
		return OnGetModularRig.Execute();
	}
	return nullptr;
}

FName FModularRigHierarchyTreeDelegates::HandleRenameElement(const FName& OldModuleName, const FName& NewName) const
{
	if (OnRenameElement.IsBound())
	{
		return OnRenameElement.Execute(OldModuleName, NewName);
	}
	return OldModuleName;
}

bool FModularRigHierarchyTreeDelegates::HandleVerifyElementNameChanged(const FName& OldModuleName, const FName& NewName, FText& OutErrorMessage) const
{
	if (OnVerifyModuleNameChanged.IsBound())
	{
		return OnVerifyModuleNameChanged.Execute(OldModuleName, NewName, OutErrorMessage);
	}
	return false;
}

bool FModularRigHierarchyTreeDelegates::HandleResolveConnector(const FRigElementKey& InConnector, const TArray<FRigElementKey>& InTargets)
{
	if (OnResolveConnector.IsBound())
	{
		OnResolveConnector.Execute(InConnector, InTargets);
		return true;
	}
	return false;
}

bool FModularRigHierarchyTreeDelegates::HandleDisconnectConnector(const FRigElementKey& InConnector)
{
	if (OnDisconnectConnector.IsBound())
	{
		OnDisconnectConnector.Execute(InConnector);
		return true;
	}
	return false;
}

void FModularRigHierarchyTreeDelegates::HandleSelectionChanged(TSharedPtr<FModularRigHierarchyTreeElement> Selection, ESelectInfo::Type SelectInfo)
{
	if (bSuspendSelectionDelegate)
	{
		return;
	}
	TGuardValue<bool> Guard(bSuspendSelectionDelegate, true);
	(void)OnSelectionChanged.ExecuteIfBound(Selection, SelectInfo);
}

bool FModularRigHierarchyTreeDelegates::ShouldAlwaysShowConnector(const FName& InConnectorName) const
{
	if (OnAlwaysShowConnector.IsBound())
	{
		return OnAlwaysShowConnector.Execute(InConnectorName);
	}
	return false;
}
