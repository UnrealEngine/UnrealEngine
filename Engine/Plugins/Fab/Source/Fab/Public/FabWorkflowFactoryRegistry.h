// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Workflows/FabWorkflowFactory.h"

class IFabWorkflowFactory;

class FAB_API FFabWorkflowFactoryRegistry
{
public:
	static bool RegisterFactory(const TSharedPtr<IFabWorkflowFactory>& InFactory);
	static void UnregisterFactory(const TSharedPtr<IFabWorkflowFactory>& InFactory);

	static const TSharedPtr<IFabWorkflowFactory>& GetFactory(const FString& ImportType);
	static bool IsAssetTypeRegistered(const FString& AssetType);

private:
	static TMap<FString, TSharedPtr<IFabWorkflowFactory>> Factories;
};
