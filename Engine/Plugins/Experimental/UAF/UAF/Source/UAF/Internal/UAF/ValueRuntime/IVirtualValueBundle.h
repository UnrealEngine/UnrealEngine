// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Misc/MemStack.h"

#define UE_API UAF_API

struct FAnimNextGraphInstance;
struct FRigUnit_ReadInputPose;
struct FAnimNextGraphLODPose;

namespace UE::UAF
{
class FValueBundleHeap;
struct FInputValueTrait;
struct FEvaluateTraversalContext;
struct FUpdateTraversalContext;
template<class TraitInterfaceType>
struct TTraitBinding;
struct IEvaluate;
struct IUpdate;
struct IUpdateTraversal;
struct IHierarchy;
struct FWeakTraitPtr;
using FChildrenArray = TArray<FWeakTraitPtr, TInlineAllocator<8, TMemStackAllocator<>>>;;
struct FTraitUpdateState;
struct FUpdateTraversalQueue;
struct FExecutionContext;
struct FWeakAnimGraphReference;
}

namespace UE::UAF
{

// Implementation of a value bundle 'virtual value' that can represent a number of underlying concepts, e.g.:
// - A concrete value bundle
// - A legacy LOD pose
// - The result of reading a referenced system's output
// - An inline or owned graph instance
class IVirtualValueBundle
{
public:
	virtual ~IVirtualValueBundle() = default;

	// Get the LOD pose this bundle represents
	virtual const FAnimNextGraphLODPose* GetLODPose() const = 0;

	// Get a value bundle - valid if this bundle is a concrete value
	virtual const FValueBundleHeap* GetValueBundle() const = 0;

	// Get an anim graph reference that represents a 'virtual' value bundle - i.e. the result of evaluating the graph in-line
	virtual const FWeakAnimGraphReference* GetAnimGraphReference() const = 0;
};

}

#undef UE_API