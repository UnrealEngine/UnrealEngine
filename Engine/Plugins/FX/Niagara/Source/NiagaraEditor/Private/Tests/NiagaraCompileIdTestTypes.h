// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "NiagaraMergeable.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "NiagaraCompileIdTestTypes.generated.h"

/** A struct whose TMap property is hashed the way node and data interface properties are hashed into compile ids. */
USTRUCT()
struct FNiagaraCompileIdTestMapData
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FName, int32> Values;
};

/** A mergeable with one property that takes part in merge equality and one transient property that must not. */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UNiagaraMergeableTestObject : public UNiagaraMergeable
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;

	UPROPERTY(Transient)
	int32 TransientValue = 0;

#if WITH_EDITOR
	UNiagaraMergeableTestObject* DuplicateWithNewMergeId(UObject* InOuter) const
	{
		return CastChecked<UNiagaraMergeableTestObject>(StaticDuplicateWithNewMergeIdInternal(InOuter));
	}
#endif
};

/**
 * Derives from UNiagaraMergeableTestObject and adds no properties, so it differs from its base by class alone. Equals on the
 * base iterates only the base's properties, which the derived object also has, so the comparison reaches the class check.
 */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UNiagaraMergeableDerivedTestObject : public UNiagaraMergeableTestObject
{
	GENERATED_BODY()
};

/** Same layout as UNiagaraMergeableTestObject, so only the class differs between the two. */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UNiagaraMergeableOtherTestObject : public UNiagaraMergeable
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;

	UPROPERTY(Transient)
	int32 TransientValue = 0;
};
