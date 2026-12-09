// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/EntityStreamingAssetUserData.h"
#include "UObject/LinkerInstancingContext.h"
#include "Entity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityStreamingAssetUserData)

UEntityStreamingAssetUserData::UEntityStreamingAssetUserData(const FObjectInitializer& ObjectInitializer) 
: Super(ObjectInitializer)
{}

#if WITH_EDITOR
void UEntityStreamingAssetUserData::AddReferencedObjects(UObject* InThis, FReferenceCollector& InCollector)
{
	Super::AddReferencedObjects(InThis, InCollector);

	UEntityStreamingAssetUserData* This = CastChecked<UEntityStreamingAssetUserData>(InThis);

	if (This->UncookedContext)
	{
		for (TPair<FName, FUncookedContext::FPackage>& LoadedPackagePair : This->UncookedContext->LoadedPackagesMap)
		{
			check(LoadedPackagePair.Value.RefCount);
			check(LoadedPackagePair.Value.Package);
			InCollector.AddReferencedObject(LoadedPackagePair.Value.Package);
			InCollector.AddReferencedObjects(LoadedPackagePair.Value.Entities);
		}
	}
}
#endif // WITH_EDITOR