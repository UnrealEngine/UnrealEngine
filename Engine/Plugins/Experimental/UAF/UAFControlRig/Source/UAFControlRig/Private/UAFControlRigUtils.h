// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UControlRig;
class USkeleton;
struct FAnimNextModuleInstance;

namespace UE::UAF::ControlRig::Utils
{
	// Verse-entity hosts have no USkeletalMeshComponent owner, so the legacy SetBindableObject paths
	// never register UControlRig::OwnerComponent and construction-event rig units (e.g.
	// FRigUnit_HierarchyImportFromSkeleton) see no source. These helpers register fallbacks from the
	// FUAFSystemOutputComponent's cached mesh skeleton and the module's world-transform data source.
	// Must be invoked before the path-specific Initialize call that fires the construction event.

	// PreferredSkeleton wins over FUAFSystemOutputComponent's mesh skeleton when non-null.
	bool TryRegisterFallbackOwnerSkeleton(UControlRig* ControlRig, FAnimNextModuleInstance* ModuleInstance, USkeleton* PreferredSkeleton);

	// Host pushes the transform into the data source each frame.
	bool TryRegisterOwnerWorldTransform(UControlRig* ControlRig, FAnimNextModuleInstance* ModuleInstance);
}
