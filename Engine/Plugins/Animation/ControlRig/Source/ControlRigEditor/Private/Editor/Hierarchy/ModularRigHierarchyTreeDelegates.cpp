// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularRigHierarchyTreeDelegates.h"

const UModularRig* FModularRigTreeDelegates::GetModularRig() const
{
	if (OnGetModularRig.IsBound())
	{
		return OnGetModularRig.Execute();
	}
	return nullptr;
}

FName FModularRigTreeDelegates::HandleRenameElement(const FName& OldModuleName, const FName& NewName) const
{
	if (OnRenameElement.IsBound())
	{
		return OnRenameElement.Execute(OldModuleName, NewName);
	}
	return OldModuleName;
}

bool FModularRigTreeDelegates::HandleVerifyElementNameChanged(const FName& OldModuleName, const FName& NewName, FText& OutErrorMessage) const
{
	if (OnVerifyModuleNameChanged.IsBound())
	{
		return OnVerifyModuleNameChanged.Execute(OldModuleName, NewName, OutErrorMessage);
	}
	return false;
}

bool FModularRigTreeDelegates::HandleResolveConnector(const FRigElementKey& InConnector, const TArray<FRigElementKey>& InTargets)
{
	if (OnResolveConnector.IsBound())
	{
		OnResolveConnector.Execute(InConnector, InTargets);
		return true;
	}
	return false;
}

bool FModularRigTreeDelegates::HandleDisconnectConnector(const FRigElementKey& InConnector)
{
	if (OnDisconnectConnector.IsBound())
	{
		OnDisconnectConnector.Execute(InConnector);
		return true;
	}
	return false;
}

void FModularRigTreeDelegates::HandleSelectionChanged(TSharedPtr<FModularRigTreeElement> Selection, ESelectInfo::Type SelectInfo)
{
	if (bSuspendSelectionDelegate)
	{
		return;
	}
	TGuardValue<bool> Guard(bSuspendSelectionDelegate, true);
	(void)OnSelectionChanged.ExecuteIfBound(Selection, SelectInfo);
}

bool FModularRigTreeDelegates::ShouldAlwaysShowConnector(const FName& InConnectorName) const
{
	if (OnAlwaysShowConnector.IsBound())
	{
		return OnAlwaysShowConnector.Execute(InConnectorName);
	}
	return false;
}
