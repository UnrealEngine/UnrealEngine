// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIDescriptorRange.h"

FRHIDescriptorRange::FRHIDescriptorRange(const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources)
	: FRHIResource(RRT_DescriptorRange)
	, Desc(InDesc)
{
	Resources.SetNum(InDesc.Count);
	ViewDescs.SetNum(InDesc.Count);
	UpdateResources(0, InResources);
}

FRHIDescriptorRange::~FRHIDescriptorRange()
{
}

void FRHIDescriptorRange::UpdateResource(int32 Index, const FRHIDescriptorResource& InResource)
{
	if (Index >= 0 && Index < Resources.Num())
	{
		Resources[Index] = InResource.Resource;
		ViewDescs[Index] = InResource.Resource ? InResource.ViewDesc : FRHIViewDesc();
	}
}

void FRHIDescriptorRange::UpdateResources(int32 StartIndex, TConstArrayView<FRHIDescriptorResource> InResources)
{
	for (int32 NewResourceIndex = 0; NewResourceIndex < InResources.Num(); NewResourceIndex++)
	{
		UpdateResource(StartIndex + NewResourceIndex, InResources[NewResourceIndex]);
	}
}
