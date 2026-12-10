// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/SoftObjectPath.h"

#if WITH_TESTS

#include "AssetHeaderPatcherTestAsset.generated.h"

/** Payload of UAssetHeaderPatcherStructuredMetadataTestObject: references the header patcher reaches through its tables, and a name. */
USTRUCT()
struct FAssetHeaderPatcherStructuredMetadataTestPayload
{
	GENERATED_BODY()

	/** Through the soft object path table. */
	UPROPERTY()
	FSoftObjectPath SoftPath;

	/** Exports and imports, through the export and import tables. */
	UPROPERTY()
	TArray<TObjectPtr<UObject>> HardRefs;

	/** Through the name map only: the header patcher does not know what it means. */
	UPROPERTY()
	FName Name;
};

/** Contributes Payload to the package structured metadata, so the header patcher tests can relocate a package with that section. */
UCLASS()
class UAssetHeaderPatcherStructuredMetadataTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FAssetHeaderPatcherStructuredMetadataTestPayload Payload;

#if WITH_EDITORONLY_DATA
	static void GetPackageStructuredMetadata(FPackageStructuredMetadataContext& Context)
	{
		Super::GetPackageStructuredMetadata(Context);
		Context.Add(CastChecked<UAssetHeaderPatcherStructuredMetadataTestObject>(Context.GetObject())->Payload);
	}
#endif
};

#endif // WITH_TESTS
