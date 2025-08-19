// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeGroomFactoryNode.h"

#include "GroomAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeGroomFactoryNode)

FString UInterchangeGroomFactoryNode::GetTypeName() const
{
	const FString TypeName = TEXT("GroomFactoryNode");
	return TypeName;
}

UClass* UInterchangeGroomFactoryNode::GetObjectClass() const
{
	return UGroomAsset::StaticClass();
}
