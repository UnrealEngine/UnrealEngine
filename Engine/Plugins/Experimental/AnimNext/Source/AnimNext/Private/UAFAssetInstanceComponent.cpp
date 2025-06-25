// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAssetInstanceComponent.h"

namespace UE::UAF::Private
{
	static thread_local FUAFAssetInstance* GCurrentAssetInstance = nullptr;
}

FUAFAssetInstanceComponent::FScopedConstructorHelper::FScopedConstructorHelper(FUAFAssetInstance& InInstance)
{
	UE::UAF::Private::GCurrentAssetInstance = &InInstance;
}

FUAFAssetInstanceComponent::FScopedConstructorHelper::~FScopedConstructorHelper()
{
	UE::UAF::Private::GCurrentAssetInstance = nullptr;
}

FUAFAssetInstanceComponent::FUAFAssetInstanceComponent()
{
	Instance = UE::UAF::Private::GCurrentAssetInstance;
}