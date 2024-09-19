// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/AnimNextGraphInstancePtr.h"

#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextGraphInstance.h"

FAnimNextGraphInstancePtr::FAnimNextGraphInstancePtr() = default;

FAnimNextGraphInstancePtr::FAnimNextGraphInstancePtr(const TSharedRef<FAnimNextGraphInstance>& InInstance)
	: Impl(InInstance)
{
}

FAnimNextGraphInstancePtr::~FAnimNextGraphInstancePtr()
{
	Release();
}

void FAnimNextGraphInstancePtr::Release()
{
	Impl.Reset();
}

bool FAnimNextGraphInstancePtr::IsValid() const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl->IsValid();
	}
	return false;
}

const UAnimNextAnimationGraph* FAnimNextGraphInstancePtr::GetAnimationGraph() const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl->GetAnimationGraph();
	}
	return nullptr;
}

UE::AnimNext::FWeakTraitPtr FAnimNextGraphInstancePtr::GetGraphRootPtr() const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl->GetGraphRootPtr();
	}
	return UE::AnimNext::FWeakTraitPtr();
}

FAnimNextGraphInstance* FAnimNextGraphInstancePtr::GetImpl() const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl.Get();
	}
	return nullptr;
}

bool FAnimNextGraphInstancePtr::UsesAnimationGraph(const UAnimNextAnimationGraph* InAnimationGraph) const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl->UsesAnimationGraph(InAnimationGraph);
	}
	return false;
}

bool FAnimNextGraphInstancePtr::IsRoot() const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl->IsRoot();
	}
	return false;
}

bool FAnimNextGraphInstancePtr::HasUpdated() const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl->HasUpdated();
	}
	return false;
}

void FAnimNextGraphInstancePtr::AddStructReferencedObjects(FReferenceCollector& Collector)
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		FAnimNextGraphInstance* ImplPtr = PinnedImpl.Get();
		Collector.AddPropertyReferences(FAnimNextGraphInstance::StaticStruct(), ImplPtr);
		PinnedImpl->AddStructReferencedObjects(Collector);
	}
}

UE::AnimNext::FGraphInstanceComponent* FAnimNextGraphInstancePtr::TryGetComponent(int32 ComponentNameHash, FName ComponentName) const
{
	if(TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin())
	{
		return PinnedImpl->TryGetComponent(ComponentNameHash, ComponentName);
	}
	return nullptr;
}

UE::AnimNext::FGraphInstanceComponent& FAnimNextGraphInstancePtr::AddComponent(int32 ComponentNameHash, FName ComponentName, TSharedPtr<UE::AnimNext::FGraphInstanceComponent>&& Component)
{
	TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin();
	check(PinnedImpl);
	return PinnedImpl->AddComponent(ComponentNameHash, ComponentName, MoveTemp(Component));
}

GraphInstanceComponentMapType::TConstIterator FAnimNextGraphInstancePtr::GetComponentIterator() const
{
	TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin();
	check(PinnedImpl);
	return PinnedImpl->GetComponentIterator();
}

void FAnimNextGraphInstancePtr::Update() const
{
	TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin();
	check(PinnedImpl);
	PinnedImpl->Update();
}

FRigVMExtendedExecuteContext& FAnimNextGraphInstancePtr::GetExtendedExecuteContext() const
{
	TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin();
	check(PinnedImpl);
	return PinnedImpl->GetExtendedExecuteContext();
}

bool FAnimNextGraphInstancePtr::RequiresPublicVariableBinding() const
{
	TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin();
	check(PinnedImpl);
	return PinnedImpl->PublicVariablesState == FAnimNextGraphInstance::EPublicVariablesState::Unbound;
}

void FAnimNextGraphInstancePtr::BindPublicVariables(TConstArrayView<UE::AnimNext::IDataInterfaceHost*> InHosts) const
{
	TSharedPtr<FAnimNextGraphInstance> PinnedImpl = Impl.Pin();
	check(PinnedImpl);
	return PinnedImpl->BindPublicVariables(InHosts);
}
