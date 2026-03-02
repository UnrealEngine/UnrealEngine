// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/WeakAnimGraphReference.h"
#include "UAF/ValueRuntime/IVirtualValueBundle.h"

#define UE_API UAFANIMGRAPH_API

namespace UE::UAF
{

struct FValueBundleImpl_ExternalGraph : public IVirtualValueBundle
{
	explicit FValueBundleImpl_ExternalGraph(const FWeakAnimGraphReference& InGraphReference)
		: WeakGraphReference(InGraphReference)
	{}

	explicit FValueBundleImpl_ExternalGraph(const FAnimGraphReference& InGraphReference)
		: WeakGraphReference(InGraphReference)
	{}

private:
	// IVirtualValueBundle interface
	UE_API virtual const FAnimNextGraphLODPose* GetLODPose() const override;
	UE_API virtual const FValueBundleHeap* GetValueBundle() const override;
	UE_API virtual const FWeakAnimGraphReference* GetAnimGraphReference() const override;

	FWeakAnimGraphReference WeakGraphReference;
};

}

#undef UE_API