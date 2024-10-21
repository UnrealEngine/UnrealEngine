// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/TraitEvent.h"
#include "TraitCore/TraitPtr.h"

#include "AnimNextGraphInstancePtr.generated.h"

class FReferenceCollector;

struct FAnimNextGraphInstance;
struct FRigUnit_AnimNextGraphEvaluator;
struct FRigUnit_AnimNextRunAnimationGraph;
class UAnimNextAnimationGraph;
class FRigVMTraitScope;
struct FRigVMExtendedExecuteContext;
struct FAnimNextExecuteContext;

namespace UE::AnimNext
{
	struct FExecutionContext;
	struct FGraphInstanceComponent;
	class IDataInterfaceHost;
	struct FAnimationGraphComponent;
}

using GraphInstanceComponentMapType = TMap<FName, TSharedPtr<UE::AnimNext::FGraphInstanceComponent>>;

// Represents an instance of an AnimNext graph
// This struct uses UE reflection because we wish for the GC to keep the graph
// alive while we own a reference to it. It is not intended to be serialized on disk with a live instance.
USTRUCT(BlueprintType, DisplayName="Animation Graph Instance")
struct ANIMNEXTANIMGRAPH_API FAnimNextGraphInstancePtr
{
	GENERATED_BODY()

	// Creates an empty graph instance that doesn't reference anything
	FAnimNextGraphInstancePtr();

	// If the graph instance is allocated, we release it during destruction
	~FAnimNextGraphInstancePtr();

	// Releases the weak ptr to the graph instance
	void Release();

	// Returns true if we have a live graph instance, false otherwise
	bool IsValid() const;

	// Returns the animation graph that will be used by this instance
	const UAnimNextAnimationGraph* GetAnimationGraph() const;

	// Returns a weak handle to the root trait instance
	UE::AnimNext::FWeakTraitPtr GetGraphRootPtr() const;

	// Returns the graph instance implementation. If the instance is invalid (i.e. its owner has released it) this returns nullptr
	FAnimNextGraphInstance* GetImpl() const;

	// Check to see if this instance data matches the provided animation graph
	bool UsesAnimationGraph(const UAnimNextAnimationGraph* InAnimationGraph) const;

	// Returns whether or not this graph instance is the root graph instance or false otherwise
	bool IsRoot() const;

	// Returns whether or not this graph instance has updated at least once
	bool HasUpdated() const;

	// Adds strong/hard object references during GC
	void AddStructReferencedObjects(class FReferenceCollector& Collector);

	// Returns a typed graph instance component, creating it lazily the first time it is queried
	template<class ComponentType>
	ComponentType& GetComponent();

	// Returns a typed graph instance component pointer if found or nullptr otherwise
	template<class ComponentType>
	ComponentType* TryGetComponent();

	// Returns a typed graph instance component pointer if found or nullptr otherwise
	template<class ComponentType>
	const ComponentType* TryGetComponent() const;

	// Returns const iterators to the graph instance component container
	GraphInstanceComponentMapType::TConstIterator GetComponentIterator() const;

	// Called each time the graph updates
	void Update() const;

	// Get the extended execute context that we own
	FRigVMExtendedExecuteContext& GetExtendedExecuteContext() const;
	
	// Whether public variables require a binding
	bool RequiresPublicVariableBinding() const;

	// Bind the variables in the supplied traits in scope to their respective public variables
	void BindPublicVariables(TConstArrayView<UE::AnimNext::IDataInterfaceHost*> InHosts) const;

private:
	// Private constructor for use by owners
	FAnimNextGraphInstancePtr(const TSharedRef<FAnimNextGraphInstance>& InInstance);

	// Returns a pointer to the specified component, or nullptr if not found
	UE::AnimNext::FGraphInstanceComponent* TryGetComponent(int32 ComponentNameHash, FName ComponentName) const;

	// Adds the specified component and returns a reference to it
	UE::AnimNext::FGraphInstanceComponent& AddComponent(int32 ComponentNameHash, FName ComponentName, TSharedPtr<UE::AnimNext::FGraphInstanceComponent>&& Component);

	// Weak ptr used to ensure references dont persist in work memory when passing this around in RivGM graphs
	// Shared ptr owned ultimately by the module/sub-graph trait
	TWeakPtr<FAnimNextGraphInstance> Impl;

	friend UAnimNextAnimationGraph;				// The graph is the one that allocates instances
	friend UE::AnimNext::FAnimationGraphComponent; // The module component owns the instances
	friend FRigUnit_AnimNextGraphEvaluator;		// We evaluate the instance
	friend FRigUnit_AnimNextRunAnimationGraph;	// We evaluate the instance
	friend UE::AnimNext::FExecutionContext;
};

template<>
struct TStructOpsTypeTraits<FAnimNextGraphInstancePtr> : public TStructOpsTypeTraitsBase2<FAnimNextGraphInstancePtr>
{
	enum
	{
		WithAddStructReferencedObjects = true,
	};
};

//////////////////////////////////////////////////////////////////////////

template<class ComponentType>
ComponentType& FAnimNextGraphInstancePtr::GetComponent()
{
	const FName ComponentName = ComponentType::StaticComponentName();
	const int32 ComponentNameHash = GetTypeHash(ComponentName);

	if (UE::AnimNext::FGraphInstanceComponent* Component = TryGetComponent(ComponentNameHash, ComponentName))
	{
		return *static_cast<ComponentType*>(Component);
	}

	return static_cast<ComponentType&>(AddComponent(ComponentNameHash, ComponentName, MakeShared<ComponentType>()));
}

template<class ComponentType>
ComponentType* FAnimNextGraphInstancePtr::TryGetComponent()
{
	const FName ComponentName = ComponentType::StaticComponentName();
	const int32 ComponentNameHash = GetTypeHash(ComponentName);

	return static_cast<ComponentType*>(TryGetComponent(ComponentNameHash, ComponentName));
}

template<class ComponentType>
const ComponentType* FAnimNextGraphInstancePtr::TryGetComponent() const
{
	const FName ComponentName = ComponentType::StaticComponentName();
	const int32 ComponentNameHash = GetTypeHash(ComponentName);

	return static_cast<ComponentType*>(TryGetComponent(ComponentNameHash, ComponentName));
}
