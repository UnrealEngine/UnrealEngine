// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBind.h"
#include "NessTypes.h"
#include "Containers/Array.h"
#include "Containers/ContainersFwd.h"
#include "Containers/Map.h"
#include "Memory/MemoryFwd.h"

namespace Ness
{

class FSchemaBatchId;
struct FStructView;

[[nodiscard]] FSchemaBatchId ParseYamlBatch(TArray64<uint8>& OutData, TArray<FStructView>& OutObjects, FUtf8StringView YamlView);
[[nodiscard]] FSchemaBatchId ParseJsonBatch(TArray64<uint8>& OutData, TArray<FStructView>& OutObjects, FUtf8StringView JsonView);

// Default instances of test runtimes, a minimal stand-in for Ness::UE::FDefaultStructs
class FTestDefaultStructs final : public IDefaultStructs
{
public:
	void BindZeroes(FBindId Id, SIZE_T Size, uint32 Alignment)
	{
		check(Alignment <= 16);
		if (Size > static_cast<SIZE_T>(Zeroes.Num()))
		{
			Zeroes.SetNumZeroed(static_cast<int32>(Size));
		}
		Bind(Id, nullptr);
	}

	template<class T>
	void BindZeroes(FBindId Id)
	{
		BindZeroes(Id, sizeof(T), alignof(T));
	}

	// @param Struct must outlive this or be dropped
	void BindStatic(FBindId Id, const void* Struct)
	{
		check(Struct);
		Bind(Id, Struct);
	}

	void Drop(FBindId Id)
	{
		verify(Instances.Remove(Id) == 1);
	}

	virtual const void* Find(FBindId Id) override
	{
		const void* const* Instance = Instances.Find(Id);
		return Instance == nullptr ? nullptr : *Instance ? *Instance : Zeroes.GetData();
	}

private:
	void Bind(FBindId Id, const void* Struct)
	{
		checkf(!Instances.Contains(Id), TEXT("Default instance already bound"));
		Instances.Add(Id, Struct);
	}

	TMap<FBindId, const void*>					Instances; // Null for all-zero defaults
	TArray<uint8, TAlignedHeapAllocator<16>>	Zeroes;
};

} // namespace Ness
