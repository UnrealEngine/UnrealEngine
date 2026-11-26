// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

/** Asset the cook tests save and cook: a value to change, and a hard reference that makes it depend on another asset. */
class UCookTestAsset : public UObject
{
	DECLARE_CLASS_INTRINSIC(UCookTestAsset, UObject, CLASS_None, TEXT("/Script/CookerTests"))

public:
	virtual void Serialize(FArchive& Ar) override;
	DECLARE_FSTRUCTUREDARCHIVE_SERIALIZER(UCookTestAsset, NO_API)

	TObjectPtr<UObject> Reference;
	int32 Value = 0;
};
