// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigHierarchyTreeDelegates.h"

FRigTreeDisplaySettings FRigTreeDelegates::DefaultDisplaySettings;

URigHierarchy* FRigTreeDelegates::GetHierarchy()
{
	if (OnGetHierarchy.IsBound())
	{
		return const_cast<URigHierarchy*>(OnGetHierarchy.Execute());
	}
	return nullptr;
}

const URigHierarchy* FRigTreeDelegates::GetHierarchy() const
{
	if (OnGetHierarchy.IsBound())
	{
		return OnGetHierarchy.Execute();
	}
	return nullptr;
}

const FRigTreeDisplaySettings& FRigTreeDelegates::GetDisplaySettings() const
{
	if (OnGetDisplaySettings.IsBound())
	{
		return OnGetDisplaySettings.Execute();
	}
	return DefaultDisplaySettings;
}

TArray<FRigHierarchyKey> FRigTreeDelegates::GetSelection() const
{
	if (OnGetSelection.IsBound())
	{
		return OnGetSelection.Execute();
	}
	if (const URigHierarchy* Hierarchy = GetHierarchy())
	{
		return Hierarchy->GetSelectedHierarchyKeys();
	}
	return {};
}

FName FRigTreeDelegates::HandleRenameElement(const FRigHierarchyKey& OldKey, const FString& NewName) const
{
	if (OnRenameElement.IsBound())
	{
		return OnRenameElement.Execute(OldKey, NewName);
	}
	return OldKey.GetFName();
}

bool FRigTreeDelegates::HandleVerifyElementNameChanged(const FRigHierarchyKey& OldKey, const FString& NewName, FText& OutErrorMessage) const
{
	if (OnVerifyElementNameChanged.IsBound())
	{
		return OnVerifyElementNameChanged.Execute(OldKey, NewName, OutErrorMessage);
	}
	return false;
}

void FRigTreeDelegates::HandleSelectionChanged(TSharedPtr<FRigTreeElement> Selection, ESelectInfo::Type SelectInfo)
{
	if (bIsChangingRigHierarchy)
	{
		return;
	}
	TGuardValue<bool> Guard(bIsChangingRigHierarchy, true);
	(void)OnSelectionChanged.ExecuteIfBound(Selection, SelectInfo);
}

FRigHierarchyKey FRigTreeDelegates::GetResolvedKey(const FRigHierarchyKey& InKey)
{
	if (OnGetResolvedKey.IsBound())
	{
		return OnGetResolvedKey.Execute(InKey);
	}
	return InKey;
}

void FRigTreeDelegates::RequestDetailsInspection(const FRigHierarchyKey& InKey)
{
	if (OnRequestDetailsInspection.IsBound())
	{
		return OnRequestDetailsInspection.Execute(InKey);
	}
}