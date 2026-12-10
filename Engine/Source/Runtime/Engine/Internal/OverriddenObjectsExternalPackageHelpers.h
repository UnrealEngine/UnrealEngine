// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/OverriddenObjectsExternalHandler.h"

#include "OverriddenObjectsExternalPackageHelpers.generated.h"

#if WITH_EDITOR

struct FAssetData;
struct FObjectExport;
class FLinkerLoad;

class FExternalObjectsOverrideHelper
{
	public:

	ENGINE_API FExternalObjectsOverrideHelper(UObject* ForOuter, UClass* InDesiredClass, FName InExternalsPropertyName);
	virtual ~FExternalObjectsOverrideHelper() = default;

	struct FExternalAsset 
	{
		EOverriddenPropertyOperation OverrideOperation;
		FName ObjectPackageName;
		FName AssetName;
		FName RemovedObjectDefaultValue;
		TWeakObjectPtr<UObject> AssetObject;
		FSoftObjectPath AssetPath;
	};

	ENGINE_API void GetOverridesFromExternalObjects();
	ENGINE_API void GetOverridesFromExternalObjects(TArray<FExternalAsset>& InOutExternalAssets, bool bOnlyDiskAssets = true ) const;

	/**
	 * The external objects of an outer and their override operations, from the asset registry: no object is loaded or resolved
	 * (AssetObject stays unset) and no instancing remapping is done. Fills OverrideOperation, ObjectPackageName, AssetName,
	 * RemovedObjectDefaultValue and AssetPath. Unless PackagePath is a temp package, the asset registry first synchronously scans PackagePath
	 * as a folder, recursively (for /Game/Maps/MyLevel: /Game/Maps/MyLevel/...), which blocks the caller until that scan completes.
	 * Not restricted to the game thread when bOnlyDiskAssets is true (the asset registry query is lock-protected); it blocks the calling
	 * thread while scanning. With bOnlyDiskAssets false it also enumerates in-memory assets: game thread or loader only.
	 * @param PackagePath The long package name of the outer: as on disk when bOnlyDiskAssets, as in memory otherwise; external objects are
	 * searched recursively under PackagePath used as a folder.
	 * @param OuterPath The path name of the outer, on disk or in memory as PackagePath; only objects directly outered to it are returned.
	 * Nothing is returned when it is empty.
	 * @param InExternalsPropertyName The property the external objects belong to; objects tagged for another property are skipped.
	 * @param bInConsiderExternalsWithoutPropertyTagsAsAdded Objects without a property tag are Adds (otherwise None).
	 * @param bOnlyDiskAssets When true, only external objects saved on disk are returned, not ones that exist in memory only.
	 */
	ENGINE_API static void GetExternalObjectOverrides(FName PackagePath, const FString& OuterPath, FName InExternalsPropertyName, bool bInConsiderExternalsWithoutPropertyTagsAsAdded, bool bOnlyDiskAssets, TArray<FExternalAsset>& OutExternalAssets);

	/**
	 * The override operations of external objects given as their asset data, by the tags GetExternalObjectOverrides reads: from the
	 * asset registry, or from the asset registry data stored in each package file (a reader that opens package headers itself).
	 * Redirectors and objects tagged for another property are skipped; no object is loaded or resolved. Every element of Assets must be
	 * non-null.
	 */
	ENGINE_API static void MakeExternalObjectOverrides(TConstArrayView<const FAssetData*> Assets, FName InExternalsPropertyName, bool bInConsiderExternalsWithoutPropertyTagsAsAdded, TArray<FExternalAsset>& OutExternalAssets);
	ENGINE_API void LoadExternalObjects(bool bFlush);
	ENGINE_API void Flush();

	ENGINE_API void SetConsiderExternalsWithoutPropertyTagsAsAdded(bool bValue);
	
	ENGINE_API void HandleRemove(UObject* RemovedObject, UObject* RemovedObjectArchetype);
	ENGINE_API void HandleAdd(UObject* RemovedObject);
	ENGINE_API void HandleRename(UObject* Object);

	ENGINE_API void RemoveExternalObjectPackage(UObject* Object, bool bCanDirtyPackage);
	ENGINE_API void RemoveExternalObjectPackage(FString ExternalAssetPackageName, FName AssetName, bool bForAnExternalRemove, bool bCanDirtyPackage);
	ENGINE_API void CreateExternalObjectPackage(UObject* Object, bool bCanDirtyPackage);
	ENGINE_API void CreateExternalRemoveObjectPackage(UObject* RemovedObjectArchetype);
	
	ENGINE_API void RemoveExternalPackages(bool bCanDirtyPackages);
	ENGINE_API void CreateExternalPackages(bool bCanDirtyPackages);

	ENGINE_API void GetAssetRegistryTags(const UObject* InObjectInOuter, FAssetRegistryTagsContext Context);

	ENGINE_API static void ImportExternalOverrides(const FLinkerLoad& Linker, const FObjectExport& Export, TArray<FDynamicImport>& OutDynamicImports);

	/**
	 * An emptied external package that exists on disk keeps a transient placeholder object, so that the save still visits the
	 * package and deletes its file. The placeholder is outered to the object that proxies the save (the level, or the prefab
	 * asset for templates) and externally packaged into the emptied package.
	 */
	static constexpr EObjectFlags DeletePlaceholderFlags = RF_Standalone | RF_Transient | RF_Transactional;
	ENGINE_API static UObject* CreateDeletePlaceholder(UObject* Outer, UClass* Class, FName Name, UPackage* Package);
	ENGINE_API static bool IsDeletePlaceholder(const UObject* Object, const UPackage* Package);
	ENGINE_API static void DiscardDeletePlaceholders(UPackage* Package);

	/**
	 * Creates the external package of the given name, or takes over one still in memory from an earlier externalization that
	 * was emptied and marked for deletion.
	 */
	ENGINE_API static UPackage* CreateOrTakeOverExternalPackage(const FString& PackageName, bool bForTemplate);

	template<class T, typename RemoveFn, typename AddFn, typename ModFn>
	void ApplyTo(TArray<T>& Objects, RemoveFn RemoveFunctor, AddFn AddFunctor, ModFn ModifyFunctor)
	{
		for (const FExternalAsset& ExternalAsset : ExternalAssets)
		{	
			if (!ExternalAsset.AssetObject.IsValid())
			{
				// In the case where no asset object was able to be loaded we need to skip the apply there's nothing that can be done
				// The loading code will a warning about this
				continue;
			}

			switch (ExternalAsset.OverrideOperation)
			{
				case EOverriddenPropertyOperation::Add:
				case EOverriddenPropertyOperation::Replace:
				{
					AddFunctor(ExternalAsset.AssetObject.Get());
				}
				break;
				case EOverriddenPropertyOperation::Remove:
				{
					int32 IndexOfRemoved = Objects.IndexOfByPredicate([&ExternalAsset](UObject* Object)
					{
						if (Object->GetArchetype() == ExternalAsset.AssetObject.Get())
						{
							return true;
						}

						// before subobject reinstance we sometime have the archetypes subobjects in the array, remove them too
						if (Object == ExternalAsset.AssetObject.Get())
						{
							return true;
						}

						return false;
					});

					if (IndexOfRemoved != INDEX_NONE)
					{
						RemoveFunctor(Objects[IndexOfRemoved], IndexOfRemoved);
					}
				}
				break;
				case EOverriddenPropertyOperation::None:
				{
					int32 IndexOfArchetype= Objects.IndexOfByPredicate([&ExternalAsset](UObject* Object)
					{
						if (Object == ExternalAsset.AssetObject->GetArchetype())
						{
							return true;
						}

						return false;
					});

					if (IndexOfArchetype != INDEX_NONE)
					{
						ModifyFunctor(ExternalAsset.AssetObject.Get(), IndexOfArchetype);
					}
				}
				break;
				default:
				{
					// nothing
				}
			}
		}
	}

	ENGINE_API void InitializeObjectArrayOverridesFromExternalAssets(TNonNullPtr<FOverridableObjectArrayOverrides> InArrayOverrides, TArray<FExternalAsset>& InFromExternalAssets, bool bLogInvalidAssets);
	ENGINE_API void InitializeObjectArrayOverridesFromObject(TNonNullPtr<FOverridableObjectArrayOverrides> InArrayOverrides, TNonNullPtr<FProperty> InProperty, TNonNullPtr<UObject> InObject);

	virtual FString GetPackageName(UObject* Object) = 0;
	virtual UObject* GetOuterForRemovePlaceholder(UObject* Object, UObject* ObjectOuteredIn) = 0;
	
	TArray<FExternalAsset> ExternalAssets;
	TArray<int32> PackagesAsyncLoadRequests;
	UObject* Outer = nullptr;
	UClass* DesiredClass =  nullptr;	
	FName PackageNameInMemory;
	FName ExternalsPropertyName;	
	bool bExternalAssetsScanned = false;
	bool bConsiderExternalsWithoutPropertyTagsAsAdded = false;
};
#endif //#if WITH_EDITOR

UCLASS(MinimalAPI)
class UOverrideRemovePlaceholder : public UObject
{
	GENERATED_BODY()

public:
	UOverrideRemovePlaceholder ();

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FSoftObjectPath OverrideRemoved;

	UPROPERTY() 
	FString OverrideProperty;

	ENGINE_API virtual bool IsEditorOnly() const override;
	ENGINE_API virtual bool IsAsset() const override;
	ENGINE_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
#endif
};
