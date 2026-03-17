// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanUnpackUtilities.h"

#if WITH_EDITOR

#include "MetaHumanCharacterPaletteLog.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Internationalization/Regex.h"
#include "Logging/StructuredLog.h"
#include "Misc/PackageName.h"
#include "PackageTools.h"
#include "Serialization/ArchiveUObject.h"
#include "UObject/Package.h"


namespace UE::MetaHuman::UnpackUtilities
{
namespace Private
{

bool TryMoveObjectToAssetPackage(TNotNull<UObject*> Object, FStringView NewAssetPackageName)
{
	UPackage* AssetPackage = UPackageTools::FindOrCreatePackageForAssetType(FName(NewAssetPackageName), Object->GetClass());
	const FString AssetName = FPackageName::GetShortName(AssetPackage);

	// Attempt to load an object from this package to see if one already exists
	const FString AssetPath = AssetPackage->GetName() + TEXT(".") + AssetName;
	UObject* ExistingAsset = LoadObject<UObject>(nullptr, *AssetPath, nullptr, LOAD_NoWarn);

	// Rename any existing object out of the way
	if (ExistingAsset)
	{
		if (UBlueprint* ExistingBlueprintAsset = Cast<UBlueprint>(ExistingAsset))
		{
			if (!ExistingAsset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_SkipGeneratedClasses))
			{
				return false;
			}
			const FName UniqueName = MakeUniqueObjectName(GetTransientPackage(), ExistingBlueprintAsset->StaticClass()); 
			ExistingBlueprintAsset->RenameGeneratedClasses(*UniqueName.ToString(), GetTransientPackage(), REN_DontCreateRedirectors);
		}
		else if (!ExistingAsset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional))
		{
			return false;
		}
	}

	if (!Object->Rename(*AssetName, AssetPackage, REN_DontCreateRedirectors))
	{
		return false;
	}

	Object->ClearFlags(RF_Transient);
	Object->SetFlags(RF_Public | RF_Transactional | RF_Standalone);
	Object->MarkPackageDirty();

	// Notify the asset registry so that the asset appears in the Content Browser
	if (!ExistingAsset)
	{
		FAssetRegistryModule::AssetCreated(Object);
	}

	return true;
}

// Helper archive to walk through all object dependencies
// Based on the implementation FPackageReferenceFinder and FImportExportCollector
struct FObjectDependencyFinder : public FArchiveUObject
{
	FObjectDependencyFinder(TNotNull<const UObject*> InTopLevelAsset, const FTopLevelAssetPath& InTopLevelAssetPath)
		: TopLevelAsset(InTopLevelAsset)
		, TopLevelAssetPath(InTopLevelAssetPath)
	{
		// Skip transient references, as these won't be duplicated.
		SetIsPersistent(true);

		// Serialization code should write to this archive rather than read from it
		SetIsSaving(true);

		// Serialize all properties, even ones that are the same as their defaults
		ArNoDelta = true;

		// Signal to custom serialize functions that we're only interested in object references.
		// This allows them to skip potentially time consuming serialization of other data.
		ArIsObjectReferenceCollector = true;

		// Bulk data never contains object references, so it can safely be skipped.
		ArShouldSkipBulkData = true;

		// We only want to find dependencies that will still be referenced after the object is 
		// duplicated.
		//
		// DuplicateTransient references are not copied during duplication, so any objects that 
		// are only referenced by DuplicateTransient properties would end up unreferenced after
		// being copied.
		//
		// Setting PPF_Duplicate here prevents the archive from following DuplicateTransient
		// references, so they won't be reported as dependencies.
		ArPortFlags = PPF_Duplicate;
	}

	virtual FArchive& operator<<(UObject*& ObjRef) override
	{
		if (IsValidObject(ObjRef))
		{
			References.Add(ObjRef);
		}

		return *this;
	}

	virtual FArchive& operator<<(FSoftObjectPath& Value) override
	{
		if (Value.GetAssetPath() == TopLevelAssetPath)
		{
			if (UObject* Obj = Value.TryLoad())
			{
				// Call IsValidObject even though Obj should be under the TopLevelAsset, in 
				// case the load was redirected to another object.
				if (IsValidObject(Obj))
				{
					References.Add(Obj);
				}
			}
		}

		return *this;
	}

	bool IsValidObject(const UObject* InObject)
	{
		return InObject != nullptr
			&& InObject->IsInOuter(TopLevelAsset);
	}

	TArray<UObject*> References;
	TNotNull<const UObject*> TopLevelAsset;
	const FTopLevelAssetPath& TopLevelAssetPath;
};

} // namespace Private

TSet<UObject*> GetDirectSubobjectsOfTopLevelAssetFromStruct(
	TNotNull<const UScriptStruct*> StructType, 
	TNotNull<const void*> StructMemory, 
	TNotNull<const UObject*> TopLevelAsset, 
	bool bRecursive)
{
	const FTopLevelAssetPath TopLevelAssetPath(TopLevelAsset);

	Private::FObjectDependencyFinder DependencyFinder(TopLevelAsset, TopLevelAssetPath);
	
	// Const cast needed because SerializeItem is non-const. 
	//
	// Neither StructType nor StructMemory will be modified.
	UScriptStruct* NonConstStructType = const_cast<UScriptStruct*>(static_cast<const UScriptStruct*>(StructType));
	void* NonConstStructMemory = const_cast<void*>(static_cast<const void*>(StructMemory));
	NonConstStructType->SerializeItem(DependencyFinder, NonConstStructMemory, nullptr);

	if (bRecursive)
	{
		return GetDirectSubobjectsOfTopLevelAssetFromRoots(DependencyFinder.References, TopLevelAsset, bRecursive);
	}

	TSet<UObject*> Result;
	Result.Reserve(DependencyFinder.References.Num());
	
	// Filter the results to only include direct subobjects
	for (UObject* Obj : DependencyFinder.References)
	{
		check(Obj);
		
		if (Obj->GetOuter() == TopLevelAsset)
		{
			Result.Add(Obj);
		}
	}

	return Result;
}

TSet<UObject*> GetDirectSubobjectsOfTopLevelAssetFromRoots(const TArray<UObject*>& RootObjects, TNotNull<const UObject*> TopLevelAsset, bool bRecursive)
{
	TSet<UObject*> Result;

	// TopLevelAsset should be an asset in a package, where the package is its direct outer
	if (!TopLevelAsset->GetOuter()->IsA<UPackage>())
	{
		UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "Can't get direct subobjects of {TopLevelAsset}, as it's not a top level asset", TopLevelAsset->GetFullName());

		return Result;
	}

	const FTopLevelAssetPath TopLevelAssetPath(TopLevelAsset);

	// Initialize with the root object
	TArray<UObject*> PendingRefs;
	PendingRefs.Append(RootObjects);

	// Keep track of all visited objects
	TSet<UObject*> RefsProcessed;

	// Iterate on all referenced objects recursively
	while (PendingRefs.Num())
	{
		UObject* Iter = PendingRefs.Pop();
		RefsProcessed.Add(Iter);

		Private::FObjectDependencyFinder DependencyFinder(TopLevelAsset, TopLevelAssetPath);
		Iter->Serialize(DependencyFinder);
		for (UObject* Obj : DependencyFinder.References)
		{
			if (!RefsProcessed.Contains(Obj))
			{
				if (bRecursive)
				{
					PendingRefs.Add(Obj);
				}

				UObject* DirectSubobjectOfAsset = Obj;
				// Walk up the outer chain to find the object that is the direct subobject of TopLevelAsset 
				while (DirectSubobjectOfAsset && DirectSubobjectOfAsset->GetOuter() != TopLevelAsset)
				{
					DirectSubobjectOfAsset = DirectSubobjectOfAsset->GetOuter();
				}

				if (DirectSubobjectOfAsset)
				{
					Result.Add(DirectSubobjectOfAsset);
				}
			}
		}
	}

	return Result;
}

bool TryUnpackObject(
	TNotNull<UObject*> Object,
	TNotNull<const UObject*> TopLevelAsset,
	FString& InOutAssetPackageName,
	TSet<FString>& OutUnpackedAssetPaths)
{
	if (!Object->IsInPackage(TopLevelAsset->GetPackage()))
	{
		// Can't unpack this object, as the asset being unpacked doesn't own it
		return false;
	}

	if (InOutAssetPackageName.Len() == 0)
	{
		// Target package name is required
		return false;
	}

	bool bIsUnpackedPathAlreadyUsed = false;
	OutUnpackedAssetPaths.Add(InOutAssetPackageName, &bIsUnpackedPathAlreadyUsed);

	if (bIsUnpackedPathAlreadyUsed)
	{
		const FRegexPattern Pattern(TEXT("^(.*)_(\\d+)$"));

		while (bIsUnpackedPathAlreadyUsed)
		{
			FRegexMatcher Matcher(Pattern, InOutAssetPackageName);

			if (Matcher.FindNext())
			{
				// The asset name is already in the format Name_Index, and so we can simply increment
				// the index
				const int32 ExistingNameIndex = FCString::Atoi(*Matcher.GetCaptureGroup(2));

				InOutAssetPackageName = FString::Format(TEXT("{0}_{1}"), { Matcher.GetCaptureGroup(1), ExistingNameIndex + 1 });
			}
			else
			{
				// Append a new index to the name, starting at 2
				InOutAssetPackageName = InOutAssetPackageName + TEXT("_2");
			}

			// Try to add the new name to see if it's unique
			OutUnpackedAssetPaths.Add(InOutAssetPackageName, &bIsUnpackedPathAlreadyUsed);
		}
	}

	return Private::TryMoveObjectToAssetPackage(Object, InOutAssetPackageName);
}

bool TryUnpackItemAssetsFromMetaData(
	const FMetaHumanPaletteItemPath& BaseItemPath,
	FMetaHumanPipelineBuiltDataCollectionMutableView ItemBuiltData,
	const FString& UnpackFolder,
	const UMetaHumanCharacterEditorPipeline::FTryUnpackObjectDelegate& TryUnpackObjectDelegate)
{
	for (const FMetaHumanGeneratedAssetMetadata& AssetMetadata : ItemBuiltData[BaseItemPath].Metadata)
	{
		if (!AssetMetadata.Object
			|| AssetMetadata.Object->GetOuter()->IsA<UPackage>())
		{
			// Ignore objects that are already at the top level of a package
			continue;
		}

		FString AssetPackagePath = UnpackFolder;

		if (!AssetMetadata.PreferredSubfolderPath.IsEmpty())
		{
			if (AssetMetadata.bSubfolderIsAbsolute)
			{
				AssetPackagePath = AssetMetadata.PreferredSubfolderPath;
			}
			else
			{
				AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredSubfolderPath;
			}
		}

		if (!AssetMetadata.PreferredName.IsEmpty())
		{
			AssetPackagePath = AssetPackagePath / AssetMetadata.PreferredName;
		}
		else
		{
			AssetPackagePath = AssetPackagePath / AssetMetadata.Object->GetName();
		}

		if (!TryUnpackObjectDelegate.Execute(AssetMetadata.Object, AssetPackagePath))
		{
			return false;
		}
	}

	return true;
}

} // namespace UE::MetaHuman::UnpackUtilities

#endif // WITH_EDITOR

