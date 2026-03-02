// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/InputPoseImpl_ExternalGraph.h"

namespace UE::UAF
{

const FAnimNextGraphLODPose* FValueBundleImpl_ExternalGraph::GetLODPose() const
{
	return nullptr;
}

const FValueBundleHeap* FValueBundleImpl_ExternalGraph::GetValueBundle() const
{
	return nullptr;
}

const FWeakAnimGraphReference* FValueBundleImpl_ExternalGraph::GetAnimGraphReference() const
{
	return &WeakGraphReference;
}

}
