// Copyright Epic Games, Inc. All Rights Reserved.

#include "FunctionReferenceTestTypes.h"

#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Package.h"

// Kept unguarded (unlike the rest of the test code) because the reflected class always needs its vtable.
void UUAFTestCreateObjectOnTagQueryAsset::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	NewObject<UUAFTestFunctionReferenceHolder>(GetTransientPackage());
	++NumObjectsCreated;
}
