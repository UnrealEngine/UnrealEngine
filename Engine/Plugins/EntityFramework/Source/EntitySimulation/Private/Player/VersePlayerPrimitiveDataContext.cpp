// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Player/VersePlayerPrimitiveDataContext.h"

#include "SceneTypes.h"

#include "Simulation.player_primitive_data_payload.gen.ipp"
#include "Simulation.player_primitive_data_context.gen.ipp"

namespace verse
{

PLAYER_PRIMITIVE_DATA_PAYLOAD_IMPL()

PLAYER_PRIMITIVE_DATA_CONTEXT_IMPL()

void player_primitive_data_context::WriteFloat(int64 Index, double Value)
{
	if (!Target || Index < 0 || Index >= FCustomPrimitiveData::NumCustomPrimitiveDataFloats)
	{
		return;
	}

	const int32 Slot = static_cast<int32>(Index);
	if (Slot + 1 > Target->Data.Num())
	{
		Target->Data.SetNumZeroed(Slot + 1);
	}

	const float NewValue = static_cast<float>(Value);
	if (Target->Data[Slot] != NewValue)
	{
		Target->Data[Slot] = NewValue;
		bDirty = true;
	}
}

void player_primitive_data_context::WriteVector4(int64 Index, double X, double Y, double Z, double W)
{
	if (!Target || Index < 0 || Index >= FCustomPrimitiveData::NumCustomPrimitiveDataFloats)
	{
		return;
	}

	const int32 Slot = static_cast<int32>(Index);
	const int32 NumToWrite = FMath::Min(4, FCustomPrimitiveData::NumCustomPrimitiveDataFloats - Slot);
	if (Slot + NumToWrite > Target->Data.Num())
	{
		Target->Data.SetNumZeroed(Slot + NumToWrite);
	}

	const float NewValues[4] = { static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z), static_cast<float>(W) };
	if (FMemory::Memcmp(&Target->Data[Slot], NewValues, NumToWrite * sizeof(float)) != 0)
	{
		FMemory::Memcpy(&Target->Data[Slot], NewValues, NumToWrite * sizeof(float));
		bDirty = true;
	}
}

}
