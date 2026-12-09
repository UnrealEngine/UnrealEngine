// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGNodeRestrictions.h"

#include "PCGGraph.h"
#include "PCGSettings.h"

#include "UObject/Class.h"

namespace PCGNodeRestrictions
{
	/**
	* Returns true if the class or any of its parents matches one of the given class paths or is declared in one of the
	* given script packages. No class loading involved. The walk stops at the stop class, which is never checked itself,
	* so base framework entries (e.g. the package declaring UPCGSettings) don't match every node.
	*/
	bool MatchesClassOrParent(const UClass* InClass, const TArray<FSoftClassPath>& InClassPaths, const TArray<FName>& InPackageNames, const UClass* InStopClass = UPCGSettings::StaticClass())
	{
		if (InClassPaths.IsEmpty() && InPackageNames.IsEmpty())
		{
			return false;
		}

		for (const UClass* CurrentClass = InClass; CurrentClass && CurrentClass != InStopClass; CurrentClass = CurrentClass->GetSuperClass())
		{
			if (InPackageNames.Contains(CurrentClass->GetClassPathName().GetPackageName()) || InClassPaths.Contains(FSoftClassPath(CurrentClass)))
			{
				return true;
			}
		}

		return false;
	}

	/**
	* Hierarchy-aware permission list check: a class is denied if it or any of its parents is explicitly denied;
	* when the list has allow entries, the class or one of its parents must be allowed.
	* @todo_pcg: Implement caching if performance is not acceptable.
	*/
	bool PassesPermissionList(const FPathPermissionList& InPermissionList, const UClass* InClass, const UClass* InStopClass = UPCGSettings::StaticClass())
	{
		if (InPermissionList.IsDenyListAll())
		{
			return false;
		}

		bool bPassesAllowList = !InPermissionList.HasAllowListEntries();
		for (const UClass* CurrentClass = InClass; CurrentClass && CurrentClass != InStopClass; CurrentClass = CurrentClass->GetSuperClass())
		{
			const FString ClassPath = CurrentClass->GetClassPathName().ToString();
			if (InPermissionList.ContainsDenyListItem(ClassPath))
			{
				return false;
			}

			bPassesAllowList = bPassesAllowList || InPermissionList.PassesFilter(ClassPath);
		}

		return bPassesAllowList;
	}
}

bool FPCGNodeRestrictionProfile::IsClassAllowed(const UClass* InClass, EPCGNodeCapabilities InCapabilities, EPCGNodeCapabilities* OutOffendingCapabilities) const
{
	if (OutOffendingCapabilities)
	{
		*OutOffendingCapabilities = EPCGNodeCapabilities::None;
	}

	if (!InClass)
	{
		return true;
	}

	if (PCGNodeRestrictions::MatchesClassOrParent(InClass, AllowedClasses, AllowedClassPackages))
	{
		return true;
	}

	if (bDefaultDeny)
	{
		return false;
	}

	if (PCGNodeRestrictions::MatchesClassOrParent(InClass, DeniedClasses, DeniedClassPackages))
	{
		return false;
	}

	const EPCGNodeCapabilities OffendingCapabilities = InCapabilities & BannedCapabilities;
	if (OffendingCapabilities != EPCGNodeCapabilities::None)
	{
		if (OutOffendingCapabilities)
		{
			*OutOffendingCapabilities = OffendingCapabilities;
		}

		return false;
	}

	return true;
}

FPCGNodeRestrictions::FPCGNodeRestrictions()
	: NodeClassPermissions(EPathPermissionListType::ClassPaths)
{
	NodeClassPermissions.OnFilterChanged().AddLambda([this]() { OnRestrictionsChangedDelegate.Broadcast(); });

	// Built-in usage profile defaults; hosts and projects can override them through the setters.
	FPCGNodeRestrictionProfile& AssetProfile = UsageProfiles.Add(EPCGGraphUsage::Asset);
	AssetProfile.BannedCapabilities = EPCGNodeCapabilities::GeneratesArtifacts;
}

FPCGNodeRestrictions& FPCGNodeRestrictions::Get()
{
	static FPCGNodeRestrictions Instance;
	return Instance;
}

void FPCGNodeRestrictions::SetBannedCapabilities(const FPCGRestrictionOwner& InOwner, EPCGNodeCapabilities InCapabilities)
{
	BannedCapabilitiesPerOwner.FindOrAdd(InOwner) = InCapabilities;
	OnRestrictionsChangedDelegate.Broadcast();
}

void FPCGNodeRestrictions::ClearBannedCapabilities(const FPCGRestrictionOwner& InOwner)
{
	if (BannedCapabilitiesPerOwner.Remove(InOwner) > 0)
	{
		OnRestrictionsChangedDelegate.Broadcast();
	}
}

EPCGNodeCapabilities FPCGNodeRestrictions::GetBannedCapabilities() const
{
	EPCGNodeCapabilities BannedCapabilities = EPCGNodeCapabilities::None;
	for (const auto& [Owner, Capabilities] : BannedCapabilitiesPerOwner)
	{
		BannedCapabilities |= Capabilities;
	}

	return BannedCapabilities;
}

void FPCGNodeRestrictions::RegisterNodeClassFilterDelegate(const FPCGRestrictionOwner& InOwner, FOnFilterNodeClasses InDelegate)
{
	NodeClassFilterDelegates.FindOrAdd(InOwner) = MoveTemp(InDelegate);
	OnRestrictionsChangedDelegate.Broadcast();
}

void FPCGNodeRestrictions::UnregisterNodeClassFilterDelegate(const FPCGRestrictionOwner& InOwner)
{
	if (NodeClassFilterDelegates.Remove(InOwner) > 0)
	{
		OnRestrictionsChangedDelegate.Broadcast();
	}
}

bool FPCGNodeRestrictions::HasRestrictions() const
{
	return NodeClassPermissions.HasFiltering() || !BannedCapabilitiesPerOwner.IsEmpty() || !NodeClassFilterDelegates.IsEmpty();
}

bool FPCGNodeRestrictions::PassesHardChecks(const UClass* InClass, EPCGNodeCapabilities InCapabilities, EPCGNodeCapabilities InBannedCapabilities, EPCGNodeCapabilities* OutOffendingCapabilities) const
{
	const EPCGNodeCapabilities OffendingCapabilities = InCapabilities & InBannedCapabilities;
	if (OffendingCapabilities != EPCGNodeCapabilities::None)
	{
		if (OutOffendingCapabilities)
		{
			*OutOffendingCapabilities = OffendingCapabilities;
		}

		return false;
	}

	return !NodeClassPermissions.HasFiltering() || PCGNodeRestrictions::PassesPermissionList(NodeClassPermissions, InClass);
}

void FPCGNodeRestrictions::FilterNodeClasses(TConstArrayView<const UClass*> InClasses, TConstArrayView<EPCGNodeCapabilities> InClassCapabilities, TArrayView<bool> InOutAllowed) const
{
	check(InClasses.Num() == InClassCapabilities.Num() && InClasses.Num() == InOutAllowed.Num());

	const EPCGNodeCapabilities BannedCapabilities = GetBannedCapabilities();

	if (NodeClassPermissions.HasFiltering() || BannedCapabilities != EPCGNodeCapabilities::None)
	{
		for (int32 Index = 0; Index < InClasses.Num(); ++Index)
		{
			if (InOutAllowed[Index] && InClasses[Index] && !PassesHardChecks(InClasses[Index], InClassCapabilities[Index], BannedCapabilities, /*OutOffendingCapabilities=*/nullptr))
			{
				InOutAllowed[Index] = false;
			}
		}
	}

	for (const auto& [Owner, Delegate] : NodeClassFilterDelegates)
	{
		if (Delegate.IsBound())
		{
			Delegate.Execute(InClasses, InOutAllowed);
		}
	}
}

bool FPCGNodeRestrictions::IsNodeClassAllowed(const UClass* InSettingsClass, EPCGNodeCapabilities InCapabilities, EPCGNodeCapabilities* OutOffendingCapabilities) const
{
	if (OutOffendingCapabilities)
	{
		*OutOffendingCapabilities = EPCGNodeCapabilities::None;
	}

	if (!InSettingsClass)
	{
		return true;
	}

	if (!PassesHardChecks(InSettingsClass, InCapabilities, GetBannedCapabilities(), OutOffendingCapabilities))
	{
		return false;
	}

	bool bAllowed = true;
	for (const auto& [Owner, Delegate] : NodeClassFilterDelegates)
	{
		if (Delegate.IsBound())
		{
			Delegate.Execute(MakeConstArrayView(&InSettingsClass, 1), MakeArrayView(&bAllowed, 1));
			if (!bAllowed)
			{
				return false;
			}
		}
	}

	return true;
}

void FPCGNodeRestrictions::SetDefaultProfile(FPCGNodeRestrictionProfile InProfile)
{
	DefaultProfile = MoveTemp(InProfile);
	OnRestrictionsChangedDelegate.Broadcast();
}

void FPCGNodeRestrictions::SetUsageProfile(EPCGGraphUsage InUsage, FPCGNodeRestrictionProfile InProfile)
{
	UsageProfiles.FindOrAdd(InUsage) = MoveTemp(InProfile);
	OnRestrictionsChangedDelegate.Broadcast();
}

void FPCGNodeRestrictions::ClearUsageProfile(EPCGGraphUsage InUsage)
{
	if (UsageProfiles.Remove(InUsage) > 0)
	{
		OnRestrictionsChangedDelegate.Broadcast();
	}
}

const FPCGNodeRestrictionProfile* FPCGNodeRestrictions::GetUsageProfile(EPCGGraphUsage InUsage) const
{
	return UsageProfiles.Find(InUsage);
}

void FPCGNodeRestrictions::SetNamedProfile(FName InProfileName, FPCGNodeRestrictionProfile InProfile)
{
	NamedProfiles.FindOrAdd(InProfileName) = MoveTemp(InProfile);
	OnRestrictionsChangedDelegate.Broadcast();
}

void FPCGNodeRestrictions::ClearNamedProfile(FName InProfileName)
{
	if (NamedProfiles.Remove(InProfileName) > 0)
	{
		OnRestrictionsChangedDelegate.Broadcast();
	}
}

const FPCGNodeRestrictionProfile* FPCGNodeRestrictions::GetNamedProfile(FName InProfileName) const
{
	return (InProfileName != NAME_None) ? NamedProfiles.Find(InProfileName) : nullptr;
}

#if WITH_EDITOR
const FPCGNodeRestrictionProfile* FPCGNodeRestrictions::GetProfileForGraph(const UPCGGraph* InGraph) const
{
	if (!InGraph)
	{
		return nullptr;
	}

	if (const FPCGNodeRestrictionProfile* NamedProfile = GetNamedProfile(InGraph->GetNodeRestrictionProfileName()))
	{
		return NamedProfile;
	}

	return GetUsageProfile(InGraph->GetGraphUsage());
}
#endif // WITH_EDITOR
