// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAssetInstanceComponent.h"

namespace UE::AnimNext::Private
{
	static thread_local FUAFAssetInstance* GCurrentAssetInstance = nullptr;
}

FUAFAssetInstanceComponent::FScopedConstructorHelper::FScopedConstructorHelper(FUAFAssetInstance& InInstance)
{
	UE::AnimNext::Private::GCurrentAssetInstance = &InInstance;
}

FUAFAssetInstanceComponent::FScopedConstructorHelper::~FScopedConstructorHelper()
{
	UE::AnimNext::Private::GCurrentAssetInstance = nullptr;
}

FUAFAssetInstanceComponent::FUAFAssetInstanceComponent()
{
	Instance = UE::AnimNext::Private::GCurrentAssetInstance;
}