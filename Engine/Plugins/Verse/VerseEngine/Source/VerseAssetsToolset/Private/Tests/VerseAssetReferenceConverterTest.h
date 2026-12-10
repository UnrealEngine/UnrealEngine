// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "VerseAssetReferenceConverterTest.generated.h"

class UVerseAssetPtr;

/** Store object for the Verse asset reference converter specs, one field per shape a Verse @editable reference takes. */
UCLASS()
class UVerseAssetReferenceTestObject : public UObject
{
	GENERATED_BODY()

public:
	/** A Verse asset reference: the field stores a UVerseAssetPtr wrapper, the asset sits inside it. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UVerseAssetPtr> AssetRef;

	/** The same reference declared optional, the shape a Verse ?asset @editable takes. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TOptional<TObjectPtr<UVerseAssetPtr>> OptionalAssetRef;

	/** Several references, the shape a Verse []asset @editable takes. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<TObjectPtr<UVerseAssetPtr>> AssetRefs;

	/** A plain object reference, which stays with the built-in reference converter. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UObject> PlainObject;
};
