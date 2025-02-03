// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeVolumeNode.h"

namespace UE::Interchange
{
	const FAttributeKey& FInterchangeVolumeNodeStaticData::GetGridDependenciesBaseKey()
	{
		static FAttributeKey AttributeKey(TEXT("__GridDependencies__"));
		return AttributeKey;
	}
}

UInterchangeVolumeNode::UInterchangeVolumeNode()
{
	GridDependencies.Initialize(Attributes, UE::Interchange::FInterchangeVolumeNodeStaticData::GetGridDependenciesBaseKey().ToString());
}

FString UInterchangeVolumeNode::GetTypeName() const
{
	return TEXT("Volume");
}

bool UInterchangeVolumeNode::GetCustomFileName(FString& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(FileName, FString);
}

bool UInterchangeVolumeNode::SetCustomFileName(const FString& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(FileName, FString);
}

int32 UInterchangeVolumeNode::GetGridDependeciesCount() const
{
	return GridDependencies.GetCount();
}

void UInterchangeVolumeNode::GetGridDependencies(TArray<FString>& OutDependencies) const
{
	GridDependencies.GetItems(OutDependencies);
}

void UInterchangeVolumeNode::GetGridDependency(const int32 Index, FString& OutDependency) const
{
	GridDependencies.GetItem(Index, OutDependency);
}

bool UInterchangeVolumeNode::AddGridDependencyUid(const FString& DependencyUid)
{
	return GridDependencies.AddItem(DependencyUid);
}

bool UInterchangeVolumeNode::RemoveGridDependencyUid(const FString& DependencyUid)
{
	return GridDependencies.RemoveItem(DependencyUid);
}

FString UInterchangeVolumeGridNode::GetTypeName() const
{
	return TEXT("VolumeGrid");
}

bool UInterchangeVolumeGridNode::GetCustomElementType(EVolumeGridElementType& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(ElementType, EVolumeGridElementType);
}

bool UInterchangeVolumeGridNode::SetCustomElementType(const EVolumeGridElementType& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(ElementType, EVolumeGridElementType);
}

bool UInterchangeVolumeGridNode::GetCustomNumComponents(int32& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(NumComponents, int32);
}

bool UInterchangeVolumeGridNode::SetCustomNumComponents(const int32& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(NumComponents, int32);
}

bool UInterchangeVolumeGridNode::GetCustomGridTransform(FTransform& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(GridTransform, FTransform);
}

bool UInterchangeVolumeGridNode::SetCustomGridTransform(const FTransform& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(GridTransform, FTransform);
}

bool UInterchangeVolumeGridNode::GetCustomGridActiveAABBMin(FIntVector& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(GridActiveAABBMin, FIntVector);
}

bool UInterchangeVolumeGridNode::SetCustomGridActiveAABBMin(const FIntVector& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(GridActiveAABBMin, FIntVector);
}

bool UInterchangeVolumeGridNode::GetCustomGridActiveAABBMax(FIntVector& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(GridActiveAABBMin, FIntVector);
}

bool UInterchangeVolumeGridNode::SetCustomGridActiveAABBMax(const FIntVector& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(GridActiveAABBMax, FIntVector);
}

bool UInterchangeVolumeGridNode::GetCustomGridActiveDimensions(FIntVector& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(GridActiveDim, FIntVector);
}

bool UInterchangeVolumeGridNode::SetCustomGridActiveDimensions(const FIntVector& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(GridActiveDim, FIntVector);
}
