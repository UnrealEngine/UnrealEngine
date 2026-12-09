// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"

#include "Containers/ArrayView.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "UObject/SoftObjectPath.h"

class UClass;
class UPCGGraph;
enum class EPCGGraphUsage : int;

struct FPCGRestrictionOwner
{
	FGuid Id;
	FName OwnerName;

	// Only need to compare/hash the GUID.
	bool operator==(const FPCGRestrictionOwner& Other) const
	{
		return Id == Other.Id;
	}

	friend uint32 GetTypeHash(const FPCGRestrictionOwner& Owner)
	{
		return GetTypeHash(Owner.Id);
	}
};

/** Node restrictions applied to graphs of a given usage context or domain. */
struct FPCGNodeRestrictionProfile
{
	/** When true, only classes matching the allowed classes/packages are available; every other class is denied. */
	bool bDefaultDeny = false;

	/** Nodes exposing any of these capabilities are not available. */
	EPCGNodeCapabilities BannedCapabilities = EPCGNodeCapabilities::None;

	/** Explicitly denied settings classes. Entries also deny their subclasses. */
	TArray<FSoftClassPath> DeniedClasses;

	/** Denied script packages: all settings classes declared in these packages are denied, as well as their subclasses declared in other packages. */
	TArray<FName> DeniedClassPackages;

	/** Settings classes always available in this profile, regardless of the other restrictions. Entries also allow their subclasses. */
	TArray<FSoftClassPath> AllowedClasses;

	/** All settings classes declared in these packages are always available in this profile, as well as their subclasses declared in other packages. */
	TArray<FName> AllowedClassPackages;

	/**
	* Returns true if the given settings class passes this profile.
	* InCapabilities are the capabilities of the node being checked (typically from UPCGSettings::GetNodeCapabilities).
	*/
	PCG_API bool IsClassAllowed(const UClass* InClass, EPCGNodeCapabilities InCapabilities, EPCGNodeCapabilities* OutOffendingCapabilities = nullptr) const;
};

/**
* Registry of node restrictions: hard restrictions imposed by the host environment (permission list, banned capabilities,
* filter delegates) and per-graph-context restriction profiles. Lives in the runtime module so that both the editor
* (palette, paste) and the graph compiler consult the same rules.
*
* Host restriction sources are owner-scoped, so hosts can atomically re-apply their rules (unregister owner + re-add).
* Registration and unregistration are expected to happen on the game thread.
*/
class FPCGNodeRestrictions
{
public:
	PCG_API static FPCGNodeRestrictions& Get();

	/**
	* Host predicate deciding which node settings classes are allowed. Called with a batch of classes (a single class is
	* passed as a one-element view); implementations write false into InOutAllowed for classes they deny, and must never
	* set an entry back to true. Entries already false may be skipped. All registered delegates must allow a class for it to pass.
	*/
	DECLARE_DELEGATE_TwoParams(FOnFilterNodeClasses, TConstArrayView<const UClass*> /*InClasses*/, TArrayView<bool> /*InOutAllowed*/);

	/**
	* Owner-scoped permission list over settings class paths (e.g. "/Script/PCG.PCGStaticMeshSpawnerSettings").
	* Deny entries win; the presence of any allow entry implies default-deny for unlisted classes.
	* Checks are hierarchy-aware: an entry applies to the class and all its subclasses.
	*/
	FPathPermissionList& GetNodeClassPermissions() { return NodeClassPermissions; }
	const FPathPermissionList& GetNodeClassPermissions() const { return NodeClassPermissions; }

	/**
	 * Bans all nodes exposing any of the given capabilities. Replaces the previous value registered by this owner.
	 * Should be used by other plugins that subtype PCG Graphs, to disable some nodes. For example, Procedural Vegetation Editor
	 * wants to ban all spawners, since it is mostly an asset workflow.
	 */
	PCG_API void SetBannedCapabilities(const FPCGRestrictionOwner& InOwner, EPCGNodeCapabilities InCapabilities);
	PCG_API void ClearBannedCapabilities(const FPCGRestrictionOwner& InOwner);

	/** Union of the banned capabilities across all owners. */
	PCG_API EPCGNodeCapabilities GetBannedCapabilities() const;

	/** On top of the "global" permission list and banned capabilities, hosts and external plugins can register arbitrary class filters. */
	PCG_API void RegisterNodeClassFilterDelegate(const FPCGRestrictionOwner& InOwner, FOnFilterNodeClasses InDelegate);
	PCG_API void UnregisterNodeClassFilterDelegate(const FPCGRestrictionOwner& InOwner);

	/** True if any host restriction source (permission list, banned capabilities or delegate) is active. */
	PCG_API bool HasRestrictions() const;

	/**
	* Batch check against the host restrictions: clears InOutAllowed entries for classes that fail the permission list,
	* the banned capabilities or any filter delegate. Entries already false are left untouched.
	* InClassCapabilities and InOutAllowed must have the same size as InClasses.
	*/
	PCG_API void FilterNodeClasses(TConstArrayView<const UClass*> InClasses, TConstArrayView<EPCGNodeCapabilities> InClassCapabilities, TArrayView<bool> InOutAllowed) const;

	/**
	* Returns true if the given settings class passes the permission list, the banned capabilities and all filter delegates.
	* InCapabilities are the capabilities of the node being checked (typically from UPCGSettings::GetNodeCapabilities).
	*/
	PCG_API bool IsNodeClassAllowed(const UClass* InSettingsClass, EPCGNodeCapabilities InCapabilities, EPCGNodeCapabilities* OutOffendingCapabilities = nullptr) const;

	/** Base restrictions applied to every graph, combined with the graph's specific profile. */
	PCG_API void SetDefaultProfile(FPCGNodeRestrictionProfile InProfile);
	const FPCGNodeRestrictionProfile& GetDefaultProfile() const { return DefaultProfile; }

	/** Restrictions applied per graph usage context. Usages without a profile have no restrictions beyond the default profile. */
	PCG_API void SetUsageProfile(EPCGGraphUsage InUsage, FPCGNodeRestrictionProfile InProfile);
	PCG_API void ClearUsageProfile(EPCGGraphUsage InUsage);
	PCG_API const FPCGNodeRestrictionProfile* GetUsageProfile(EPCGGraphUsage InUsage) const;

	/** Profiles selected by name when a graph type declares one (UPCGGraph::GetNodeRestrictionProfileName), taking precedence over the usage profile. */
	PCG_API void SetNamedProfile(FName InProfileName, FPCGNodeRestrictionProfile InProfile);
	PCG_API void ClearNamedProfile(FName InProfileName);
	PCG_API const FPCGNodeRestrictionProfile* GetNamedProfile(FName InProfileName) const;

#if WITH_EDITOR
	/** Resolves the specific profile for a graph: its declared named profile if any, otherwise the profile for its usage context. Null if the graph has no specific restrictions. */
	PCG_API const FPCGNodeRestrictionProfile* GetProfileForGraph(const UPCGGraph* InGraph) const;
#endif

	/** Broadcast whenever any restriction source changes, e.g. to refresh node palettes. */
	FSimpleMulticastDelegate& OnRestrictionsChanged() { return OnRestrictionsChangedDelegate; }

private:
	PCG_API FPCGNodeRestrictions();

	/** Permission list + banned capabilities check shared by FilterNodeClasses and IsNodeClassAllowed. */
	bool PassesHardChecks(const UClass* InClass, EPCGNodeCapabilities InCapabilities, EPCGNodeCapabilities InBannedCapabilities, EPCGNodeCapabilities* OutOffendingCapabilities) const;

	FPathPermissionList NodeClassPermissions;
	TMap<FPCGRestrictionOwner, EPCGNodeCapabilities> BannedCapabilitiesPerOwner;
	TMap<FPCGRestrictionOwner, FOnFilterNodeClasses> NodeClassFilterDelegates;
	FPCGNodeRestrictionProfile DefaultProfile;
	TMap<EPCGGraphUsage, FPCGNodeRestrictionProfile> UsageProfiles;
	TMap<FName, FPCGNodeRestrictionProfile> NamedProfiles;
	FSimpleMulticastDelegate OnRestrictionsChangedDelegate;
};
