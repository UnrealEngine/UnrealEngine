// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaterialBridge.h"

namespace UE::Ava
{

void FMaterialBridge::Initialize()
{
	BridgedType = OnGetBridgedType();
}

const UStruct* FMaterialBridge::GetBridgedType() const
{
	return BridgedType;
}

void FMaterialBridge::ForEachUsedMaterial(FConstDataView InDataView, TFunctionRef<void(UMaterialInterface*)> InFunc, const FGetUsedMaterialOptions& InOptions) const
{
	if (InDataView.IsValidFor(BridgedType))
	{
		OnForEachUsedMaterial(InDataView, InFunc, InOptions);
	}
}

} // UE::Ava
