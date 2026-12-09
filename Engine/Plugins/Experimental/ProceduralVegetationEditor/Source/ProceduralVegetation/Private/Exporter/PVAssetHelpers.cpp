// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Exporter/PVAssetHelpers.h"

#include "Editor.h"
#include "IAssetTools.h"
#include "ObjectTools.h"
#include "PackageTools.h"
#include "ProceduralVegetation.h"
#include "ProceduralVegetationLink.h"
#include "RenderUtils.h"
#include "Selection.h"

#include "AssetRegistry/IAssetRegistry.h"

#include "Helpers/PVUtilities.h"

#include "Params/PVExportParams.h"

#include "Subsystems/AssetEditorSubsystem.h"

#include "UObject/Package.h"

namespace PV::Utilities
{
	EGetValidAssetPathResult GetValidAssetPath(
		const EPVAssetReplacePolicy AssetReplacePolicy,
		UClass* AssetClass,
		FString& InOutPackageName,
		FString& InOutAssetName
	)
	{
		if (!FPackageName::IsValidTextForLongPackageName(InOutPackageName))
		{
			return EGetValidAssetPathResult::InvalidPath;
		}

		if (FindPackage(nullptr, *InOutPackageName) != nullptr || FPackageName::DoesPackageExist(InOutPackageName))
		{
			if (AssetReplacePolicy == EPVAssetReplacePolicy::Append)
			{
				IAssetTools::Get().CreateUniqueAssetName(InOutPackageName, TEXT(""), InOutPackageName, InOutAssetName);
			}
			else if (AssetReplacePolicy == EPVAssetReplacePolicy::Ignore)
			{
				return EGetValidAssetPathResult::SkipAsset;
			}
		}

		if (PV::Utilities::DoesConflictingPackageExist(InOutPackageName, AssetClass))
		{
			return EGetValidAssetPathResult::ConflictingPackageExist;
		}

		return EGetValidAssetPathResult::Success;
	}

	void CleanupPackages(const TArray<UPackage*>& Packages)
	{
		TArray<UPackage*> PackagesToReload;
		PackagesToReload.Reserve(Packages.Num());

		TArray<UObject*> ObjectsToDelete;
		ObjectsToDelete.Reserve(Packages.Num());

		for (UPackage* Package : Packages)
		{
			if (Package->HasAnyPackageFlags(PKG_InMemoryOnly))
			{
				if (UObject* Asset = Package->FindAssetInPackage())
				{
					ObjectsToDelete.Add(Asset);
				}
			}
			else
			{
				PackagesToReload.Add(Package);
			}
		}

		if (PackagesToReload.Num() > 0)
		{
			FText UnloadError;
			UPackageTools::ReloadPackages(PackagesToReload, UnloadError, EReloadPackagesInteractionMode::AssumePositive);
		}

		if (ObjectsToDelete.Num() > 0)
		{
			ObjectTools::ForceDeleteObjects(ObjectsToDelete, false);
		}
	}

	void DeletePackage(const UPackage* InPackage)
	{
		TArray<UObject*> PackageObjects;
		GetObjectsWithPackage(InPackage, PackageObjects, EGetObjectsFlags::None);
		for (UObject* ExistingObject : PackageObjects)
		{
			ExistingObject->MarkAsGarbage();
			IAssetRegistry::Get()->AssetDeleted(ExistingObject);
		}
	}

	UPackage* CreateAssetPackage(const FString& LongPackageName)
	{
		UPackage* Package = LoadPackage(nullptr, *LongPackageName, LOAD_None);

		if (Package == nullptr)
		{
			Package = CreatePackage(*LongPackageName);
		}

		// LoadPackage can return an in-memory UPackage stub even when no file exists on disk
		// (e.g. left behind by a prior failed LoadObject on the same path), so it isn't a
		// reliable signal that the asset is already saved. DoesPackageExist consults disk truth.
		if (!FPackageName::DoesPackageExist(LongPackageName))
		{
			Package->SetPackageFlags(PKG_NewlyCreated);
		}

		return Package;
	}

	void ReplaceAssetInPackage(const TObjectPtr<UObject>& NewObject)
	{
		UPackage* Package = NewObject->GetPackage();

		const FString ObjectName = FPackageName::GetShortName(Package->GetName());
		TArray<UObject*> PackageObjects;
		GetObjectsWithPackage(Package, PackageObjects, EGetObjectsFlags::None);
		PackageObjects = PackageObjects.FilterByPredicate(
			[&](UObject* Object)
				{
					return Object != NewObject;
				}
		);
		for (UObject* ExistingObject : PackageObjects)
		{
			// Mimic ObjectTools::DeleteSingleObject. 
			// Deselect the old asset, close any open editors for the asset,
			// notify the asset registry, and clear relevant flags on object.
			//
			// Additionally call ObjectTools::ForceReplaceReferences to ensure
			// references to ExistingObject gets updated in the engine, and finally
			// rename the object so that we can rename the NewObject to the same location
			// as the old asset.

			if (GEditor)
			{
				GEditor->GetSelectedObjects()->Deselect(ExistingObject);

				if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
				{
					AssetEditorSubsystem->CloseAllEditorsForAsset(ExistingObject);
				}
			}

			// Technically shouldn't be possible for ExistingObject class to differ from NewObject class.
			// However, we check here as ObjectTools::ForceReplaceReferences only makes sense for objects of the same type.
			// We want to delete all other objects regardless.
			if (ExistingObject->IsA(NewObject->GetClass()))
			{
				TArray<UObject*> ObjectsToReplace = {ExistingObject};
				ObjectTools::ForceReplaceReferences(NewObject, ObjectsToReplace);
			}

			ExistingObject->MarkPackageDirty();
			IAssetRegistry::Get()->AssetDeleted(ExistingObject);
			ExistingObject->ClearFlags(NewObjectFlags);

			// Remove the deleted object out of the package and mark as garbage
			const FString NewName = MakeUniqueObjectName(GetTransientPackage(), ExistingObject->GetClass(),
				*(ExistingObject->GetName() + "_DEADOBJECT")).ToString();
			ExistingObject->Rename(*NewName, GetTransientPackage(), REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);
			ExistingObject->MarkAsGarbage();
		}

		NewObject->Rename(*ObjectName, Package, REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);

		// If this is a newly created asset then the asset registry will be notified by ExportCollectionAsMesh.
		// If not then we notify asset registry manually here to ensure it's aware of the swapped in asset.
		if (!Package->HasAnyPackageFlags(PKG_NewlyCreated))
		{
			IAssetRegistry::Get()->AssetCreated(NewObject);
		}
	}

	void AttachProceduralVegetationLink(UObject* InExportedMesh, const TObjectPtr<UProceduralVegetation>& InProceduralVegetation)
	{
		if (IInterface_AssetUserData* IAssetUserData = Cast<IInterface_AssetUserData>(InExportedMesh))
		{
			UProceduralVegetationLink* Data = NewObject<UProceduralVegetationLink>(InExportedMesh);
			Data->Source = InProceduralVegetation;

			IAssetUserData->AddAssetUserData(Data);
		}
	}

	bool IsEngineContentPath(const FString& InPackageOrObjectPath)
	{
		return InPackageOrObjectPath.StartsWith(TEXT("/Engine/"));
	}

	bool IsNaniteSupported()
	{
		return DoesPlatformSupportNanite(GMaxRHIShaderPlatform);
	}
}

#endif // WITH_EDITOR
