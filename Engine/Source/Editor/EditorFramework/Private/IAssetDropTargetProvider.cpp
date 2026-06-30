// Copyright Epic Games, Inc. All Rights Reserved.

#include "IAssetDropTargetProvider.h"

namespace
{
	IAssetDropTargetProvider* GAssetDropTargetProvider = nullptr;
}

void IAssetDropTargetProvider::Set(IAssetDropTargetProvider* InInstance)
{
	GAssetDropTargetProvider = InInstance;
}

IAssetDropTargetProvider* IAssetDropTargetProvider::Get()
{
	return GAssetDropTargetProvider;
}
