// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "String/FormatStringSan.h"
#include "Templates/TypeHash.h"
#include "UObject/ObjectMacros.h"
#include "PropertyInterfaceKey.generated.h"

class FArchive;

struct FPropertyInterfaceKey;

USTRUCT()
struct FPropertyInterfaceKey
{
	GENERATED_BODY()

public:
	FPropertyInterfaceKey() = default;
	VERSEASSETS_API static FPropertyInterfaceKey MakeKey();
	bool IsValid() const
	{
		return Id != 0;
	}

	friend uint32 GetTypeHash(FPropertyInterfaceKey UserKey)
	{
		return GetTypeHash(UserKey.Id);
	}

	bool operator ==(const FPropertyInterfaceKey& Other) const
	{
		return Other.Id == Id;
	}

	FString ToString() const
	{
		return LexToString(Id);
	}

	VERSEASSETS_API friend FArchive& operator<<(FArchive& Ar, FPropertyInterfaceKey& Key);

private:
	UPROPERTY()
	int64 Id = 0;
};