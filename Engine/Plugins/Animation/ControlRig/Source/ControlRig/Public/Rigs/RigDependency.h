// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "RigDependencyRecords.h"

#define UE_API CONTROLRIG_API

class UControlRig;
class URigVM;

/**
 * IRigDependenciesProvider provides an interface for constructing and passing elements dependencies to functions that need to perform dependency tests.
 * This is currently mainly used to ensure that certain rig elements are not dependent on each other (parent switching, constraints ordering, etc.) 
 */

struct IRigDependenciesProvider
{
	virtual ~IRigDependenciesProvider() = default;
	virtual const TRigHierarchyDependencyMap& GetRigHierarchyDependencies() const = 0;
};

/**
 * FEmptyRigDependenciesProvider is the default dependency provider (no dependency at all) 
 */

struct FEmptyRigDependenciesProvider : public IRigDependenciesProvider
{
	virtual ~FEmptyRigDependenciesProvider() override = default;
	UE_API virtual const TRigHierarchyDependencyMap& GetRigHierarchyDependencies() const override;
};

/**
 * FRigDependenciesProviderForVM builds a dependency map based on the provided RigVM's instructions
 */

struct FRigDependenciesProviderForVM : public IRigDependenciesProvider
{
	FRigDependenciesProviderForVM() = default;
	UE_API FRigDependenciesProviderForVM(UControlRig* InControlRig, FName InEventName = NAME_None);
	virtual ~FRigDependenciesProviderForVM() override = default;
	
	UE_API virtual const TRigHierarchyDependencyMap& GetRigHierarchyDependencies() const override;

	UE_API UControlRig* GetControlRig() const;

protected:

	TWeakObjectPtr<UControlRig> WeakControlRig = nullptr;
	FName EventName = NAME_None;
	
	mutable TRigHierarchyDependencyMap CachedDependencies;
	mutable uint32 TopologyHash = 0;
};

/**
 * FRigDependenciesProviderForControlRig builds a dependency map based on the provided rig.
 * This works both for graph based control rigs or modular control rigs.
 */

struct FRigDependenciesProviderForControlRig : public FRigDependenciesProviderForVM
{
	FRigDependenciesProviderForControlRig() = default;
	UE_API FRigDependenciesProviderForControlRig(UControlRig* InControlRig, FName InEventName = NAME_None);
	virtual ~FRigDependenciesProviderForControlRig() override = default;
	
	UE_API virtual const TRigHierarchyDependencyMap& GetRigHierarchyDependencies() const override;

protected:

	TMap<FName, TSharedPtr<FRigDependenciesProviderForVM>> ModuleDependencyProviders;
};

#undef UE_API
