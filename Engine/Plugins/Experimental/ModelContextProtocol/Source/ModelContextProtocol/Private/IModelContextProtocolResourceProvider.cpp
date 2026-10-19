// Copyright Epic Games, Inc. All Rights Reserved.

#include "IModelContextProtocolResourceProvider.h"
#include "ModelContextProtocolResources.h"

IModelContextProtocolResourceProvider::~IModelContextProtocolResourceProvider()
{}

bool IModelContextProtocolResourceProvider::CanReadResource(const FString& Uri) const
{
	FModelContextProtocolResourceDescriptorList Descriptors;
	ListResources(Descriptors);
	return Descriptors.FindResourceProvider(Uri).IsValid();
}
