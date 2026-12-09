// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/Entity/AssetUserDataEntity.h"
#include "Streaming/Entity/EntityInitializerImmediate.h"
#include "Streaming/Entity/EntityInitializerIncremental.h"
#include "Streaming/Entity/EntityStreamingCellEntity.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Entity.h"
#if WITH_EDITOR
#include "AssetRegistry/ARFilter.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#endif // WITH_EDITOR
#include "UObject/LinkerInstancingContext.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetUserDataEntity)

UEntityStreamingAssetUserDataEntity::UEntityStreamingAssetUserDataEntity(const FObjectInitializer& ObjectInitializer)
: Super(ObjectInitializer)
{}

TUniquePtr<IEntityInitializer> UEntityStreamingAssetUserDataEntity::MakeEntityInitializer(const IEntityInitializer::FParams& InParams) const
{
	return MakeUnique<FEntityInitializerIncremental>(InParams, InParams.InitializeCell->LoadedEntities);
}

void UEntityStreamingAssetUserDataEntity::PopulateLoadedEntities(FStreamingCellInstance& Cell, const UPackage* LoadedPackage)
{
	ForEachObjectWithPackage(LoadedPackage,
		[&Cell](UObject* LoadedObject)
		{
			if (verse::entity* LoadedEntity = Cast<verse::entity>(LoadedObject))
			{
				Cell.LoadedEntities.Add(LoadedEntity);
			}
			return true;
		}, EGetObjectsFlags::None);
}

#if WITH_EDITOR
void UEntityStreamingAssetUserDataEntity::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	// This object is saved in the map, so these dependencies are added on the map package.
	Super::OnCookEvent(CookEvent, CookContext);
	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && CookContext.IsCooking())
	{
		// The cell list is compiled from every entity, including those of cells that stay in the map.
		for (FName EntityPackage : CookEntityPackages)
		{
			CookContext.AddSaveBuildDependency(UE::Cook::FCookDependency::Package(EntityPackage));
		}

		// External entity packages are saved under a folder named after the map. A package added there is not in the list above.
		FARFilter Filter;
		Filter.bRecursivePaths = true;
		Filter.bIncludeOnlyOnDiskAssets = true;
		Filter.PackagePaths.Add(FEntityStreamingCellEntity::GetPackageOnDiskName(GetPackage()));
		CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::AssetRegistryQuery(MoveTemp(Filter)));
	}
}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
void UEntityStreamingAssetUserDataEntity::AppendToClassSchema(FAppendToClassSchemaContext& Context)
{
	Super::AppendToClassSchema(Context);

	// This object is saved in the map: a new version recooks the map in an incremental cook, which then gets the new hash of every cell.
	const uint32 Version = FEntityStreamingCellEntity::CellPackageGenerationVersion;
	Context.Update(&Version, sizeof(Version));
}
#endif // WITH_EDITORONLY_DATA
