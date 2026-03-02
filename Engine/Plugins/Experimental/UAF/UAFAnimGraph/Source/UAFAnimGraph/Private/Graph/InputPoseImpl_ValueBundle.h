// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/AnimNext_LODPose.h"
#include "Graph/WeakAnimGraphReference.h"
#include "UAF/ValueRuntime/IVirtualValueBundle.h"
#include "UAF/ValueRuntime/ValueBundle.h"

#define UE_API UAFANIMGRAPH_API

namespace UE::UAF
{

struct FValueBundleImpl_ValueBundle : public IVirtualValueBundle
{
	explicit FValueBundleImpl_ValueBundle(const FAnimNextGraphLODPose& InPose)
		: Pose(InPose)
	{}

	explicit FValueBundleImpl_ValueBundle(FAnimNextGraphLODPose&& InPose)
		: Pose(MoveTemp(InPose))
	{}

	explicit FValueBundleImpl_ValueBundle(const FValueBundleHeap& InValueBundle)
		: ValueBundle(InValueBundle)
	{}
	
		explicit FValueBundleImpl_ValueBundle(FValueBundleHeap&& InValueBundle)
		: ValueBundle(MoveTemp(InValueBundle))
	{}
	
	// IVirtualValueBundle interface
	virtual const FAnimNextGraphLODPose* GetLODPose() const override;
	virtual const FValueBundleHeap* GetValueBundle() const override;
	virtual const FWeakAnimGraphReference* GetAnimGraphReference() const override { return nullptr; }

private:
	FAnimNextGraphLODPose Pose;
	FValueBundleHeap ValueBundle;
};

}

#undef UE_API