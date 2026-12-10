// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "ObjectDataLayout.generated.h"

class UObject;

/**
 * What an export holds after its tagged properties when its class writes nothing of its
 * own: the end of UObject::Serialize, for an object that has no guid for lazy pointers. It
 * has no member; the layout of what a class writes after that derives from it.
 */
USTRUCT()
struct FObjectDataLayout
{
	GENERATED_BODY()

	EDGRAPHSTANDALONE_API bool Serialize(FArchive& Ar);

	/** The export a layout is reading or writing; null outside the Serialize of a layout. */
	EDGRAPHSTANDALONE_API static UObject* GetSerializedExport();
};

template<>
struct TStructOpsTypeTraits<FObjectDataLayout> : public TStructOpsTypeTraitsBase2<FObjectDataLayout>
{
	enum
	{
		WithSerializer = true,
	};
};
