// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shader/Preshader.h"

namespace UE::Shader
{

void FPreshaderData::WriteData(const void* Value, uint32 Size)
{
	Data.Append((uint8*)Value, Size);
}

void FPreshaderData::WriteName(const FScriptName& Name)
{
	int32 Index = Names.Find(Name);
	if (Index == INDEX_NONE)
	{
		Index = Names.Add(Name);
	}

	check(Index >= 0 && Index <= 0xffff);
	Write((uint16)Index);
}

void FPreshaderData::WriteValue(const FValue& Value)
{
	const int32 NumComponents = Value.Type.GetNumComponents();

	check(!Value.Type.IsObject() && !Value.Type.IsStruct());

	Write(Value.Type.ValueType);
	for (int32 Index = 0; Index < NumComponents; ++Index)
	{
		const EValueComponentType ComponentType = Value.Type.GetComponentType(Index);
		const int32 ComponentSize = GetComponentTypeSizeInBytes(ComponentType);
		const FValueComponent Component = Value.GetComponent(Index);
		WriteData(&Component.Packed, ComponentSize);
	}
}

} // namespace UE::Shader
