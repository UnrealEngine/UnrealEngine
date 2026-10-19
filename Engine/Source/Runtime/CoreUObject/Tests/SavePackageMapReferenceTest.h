// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

#include "SavePackageMapReferenceTest.generated.h"

#if WITH_TESTS

/** References an object in a map package, through a runtime, an editor-only, or a soft property. */
UCLASS()
class USavePackageMapReferenceTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UObject> Reference;

	UPROPERTY()
	TSoftObjectPtr<UObject> SoftReference;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UObject> EditorOnlyReference;
#endif
};

/** Only exists in the editor, so it is harvested in the editor realm alone. */
UCLASS()
class USavePackageMapReferenceTestEditorOnlyObject : public USavePackageMapReferenceTestObject
{
	GENERATED_BODY()

public:
	virtual bool IsEditorOnly() const override
	{
		return true;
	}
};

#endif // WITH_TESTS
