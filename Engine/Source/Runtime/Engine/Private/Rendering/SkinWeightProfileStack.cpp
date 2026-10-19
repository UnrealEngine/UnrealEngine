// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rendering/SkinWeightProfileStack.h"
#include "String/Join.h"

FString FSkinWeightProfileStack::GetUniqueId() const
{
	TStringBuilder<256> IdString(InPlace, UE::String::JoinBy(Layers, [](FName InLayerName) { return InLayerName.ToString(); }, TEXT("-")));
	return IdString.ToString();
}
