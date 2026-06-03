// Copyright Epic Games, Inc. All Rights Reserved.

#include "Subsystems/MaterialShaderValueTypeSubsystem.h"
#include "MaterialGraph/MaterialShaderValueTypeObject.h"

UMaterialShaderValueTypeObject* UMaterialShaderValueTypeSubsystem::GetOrCreate(UE::Shader::EValueType InType, bool bInIsHalf)
{
	static_assert((uint8)UE::Shader::EValueType::Num < 0x80u);

	const uint8 Key = static_cast<uint8>(InType) | (bInIsHalf ? 0x80u : 0u);
	TObjectPtr<UMaterialShaderValueTypeObject>& Slot = Flyweights.FindOrAdd(Key);
	if (!Slot)
	{
		Slot = NewObject<UMaterialShaderValueTypeObject>(this);
		Slot->ValueType = InType;
		Slot->bIsHalf = bInIsHalf;
	}
	return Slot;
}
