// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "VerseAssetPickerTestObject.generated.h"

class UVerseAssetPtr;

/** Stands in for a component with a Verse asset field, such as a mesh component material slot, in the asset picker tests. */
UCLASS(MinimalAPI, Transient)
class UVerseAssetPickerTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UVerseAssetPtr> Material;
};
