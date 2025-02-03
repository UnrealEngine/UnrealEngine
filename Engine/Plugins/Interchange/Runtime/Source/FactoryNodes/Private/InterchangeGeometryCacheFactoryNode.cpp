// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeGeometryCacheFactoryNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeGeometryCacheFactoryNode)

UInterchangeGeometryCacheFactoryNode::UInterchangeGeometryCacheFactoryNode()
{
	AssetClass = nullptr;
}

void UInterchangeGeometryCacheFactoryNode::InitializeGeometryCacheNode(const FString& UniqueID, const FString& DisplayLabel, const FString& InAssetClass)
{
	bIsNodeClassInitialized = false;
	InitializeNode(UniqueID, DisplayLabel, EInterchangeNodeContainerType::FactoryData);

	FString OperationName = GetTypeName() + TEXT(".SetAssetClassName");
	InterchangePrivateNodeBase::SetCustomAttribute<FString>(*Attributes, ClassNameAttributeKey, OperationName, InAssetClass);
	FillAssetClassFromAttribute();
}

FString UInterchangeGeometryCacheFactoryNode::GetTypeName() const
{
	const FString TypeName = TEXT("GeometryCacheNode");
	return TypeName;
}

UClass* UInterchangeGeometryCacheFactoryNode::GetObjectClass() const
{
	ensure(bIsNodeClassInitialized);
	return AssetClass.Get() != nullptr ? AssetClass.Get() : UGeometryCache::StaticClass();
}

void UInterchangeGeometryCacheFactoryNode::FillAssetClassFromAttribute()
{
#if WITH_ENGINE
	FString OperationName = GetTypeName() + TEXT(".GetAssetClassName");
	FString ClassName;
	InterchangePrivateNodeBase::GetCustomAttribute<FString>(*Attributes, ClassNameAttributeKey, OperationName, ClassName);
	if (ClassName.Equals(UGeometryCache::StaticClass()->GetName()))
	{
		AssetClass = UGeometryCache::StaticClass();
		bIsNodeClassInitialized = true;
	}
#endif
}

bool UInterchangeGeometryCacheFactoryNode::SetNodeClassFromClassAttribute()
{
	if (!bIsNodeClassInitialized)
	{
		FillAssetClassFromAttribute();
	}
	return bIsNodeClassInitialized;
}
