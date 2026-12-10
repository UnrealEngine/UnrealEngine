// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/GloballyUniqueHandleBase.h"
#include "TimerHandle.generated.h"

DECLARE_DYNAMIC_DELEGATE(FTimerDynamicDelegate);

/** Unique handle that can be used to distinguish timers that have identical delegates. */
USTRUCT(BlueprintType)
struct FTimerHandle : public FGloballyUniqueHandleBase
{
	GENERATED_BODY()

	UE_DECLARE_GLOBALLY_UNIQUE_HANDLE(FTimerHandle)

	friend class FTimerManager;
	friend class FTimerManagerMigration;
	friend struct FTimerHeapOrder;

private:
	static constexpr uint32 IndexBits        = 24;
	static constexpr uint32 SerialNumberBits = 40;

	static_assert(IndexBits + SerialNumberBits == 64, "The space for the timer index and serial number should total 64 bits");

	static constexpr int32  MaxIndex        = (int32)1 << IndexBits;
	static constexpr uint64 MaxSerialNumber = (uint64)1 << SerialNumberBits;

	void SetIndexAndSerialNumber(int32 Index, uint64 SerialNumber)
	{
		check(Index >= 0 && Index < MaxIndex);
		check(SerialNumber < MaxSerialNumber);
		SetHandleValue((SerialNumber << IndexBits) | (uint64)(uint32)Index);
		SetGeneratedByServerId(FRemoteServerId::GetLocalServerId());
	}

	inline int32 GetIndex() const
	{
		return (int32)(GetHandleValue() & (uint64)(MaxIndex - 1));
	}

	inline uint64 GetSerialNumber() const
	{
		return GetHandleValue() >> IndexBits;
	}
};
