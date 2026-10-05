// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetRegistry/AssetRegistryTagUpgrade.h"

#if WITH_EDITOR

#include "Algo/BinarySearch.h"
#include "Async/SharedLock.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeLock.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace UE::AssetRegistry
{

// Normalizes a single AssetRegistry-searchable object/soft-object tag value from its legacy format to the current
// pathname format. This is deliberately independent of the deprecated ThreadedPostLoadAssetRegistryTags so old assets
// can still be upgraded after that virtual is removed.
static void PostLoadAssetRegistryTagProperty(FProperty* Prop, UObject::FPostLoadAssetRegistryTagsContext& Context)
{
	// This TagType is ignored by the asset registry
	const UObject::FAssetRegistryTag::ETagType TagType = UObject::FAssetRegistryTag::ETagType::TT_Alphabetical;

	if (Prop->HasAnyPropertyFlags(CPF_AssetRegistrySearchable))
	{
		if (FSoftObjectProperty* SoftObjectProp = CastField<FSoftObjectProperty>(Prop))
		{
			// Old files may contain legacy format of FSoftObjectPtr::ToString() which used to return
			// an export path (ClassName'/Package/Name.ObjectName') however it now returns just a pathname (/Package/Name.ObjectName)
			FString ExportPath = Context.GetAssetData().GetTagValueRef<FString>(Prop->GetFName());
			int32 ClassSeparatorIndex = -1;
			if (!ExportPath.IsEmpty() && ExportPath[0] != '/' && ExportPath.FindChar('\'', ClassSeparatorIndex))
			{
				// Strip the class name and leave just the pathname of an object
				FString ObjectPath = FPackageName::ExportTextPathToObjectPath(ExportPath);
				Context.AddTagToUpdate(UObject::FAssetRegistryTag(Prop->GetFName(), ObjectPath, TagType));
			}
		}
		else if (Prop->IsA<FObjectPropertyBase>())
		{
			// Update the export path for short class names, but leave None alone to match save behavior
			FObjectPropertyBase* PropertyObject = CastFieldChecked<FObjectPropertyBase>(Prop);
			FString ExportPath = Context.GetAssetData().GetTagValueRef<FString>(Prop->GetFName());
			if (!ExportPath.IsEmpty() && ExportPath[0] != '/' && ExportPath != TEXT("None"))
			{
				FString ObjectPath = FPackageName::ExportTextPathToObjectPath(ExportPath);
				ExportPath = FObjectPropertyBase::GetExportPath(PropertyObject->PropertyClass->GetClassPathName(), ObjectPath);
				Context.AddTagToUpdate(UObject::FAssetRegistryTag(Prop->GetFName(), ExportPath, TagType));
			}
		}
	}
}

void PostLoadAssetRegistrySearchableProperties(UClass* Class, UObject::FPostLoadAssetRegistryTagsContext& Context)
{
	if (!Class->HasAssetRegistrySearchableProperties())
	{
		return;
	}

	UScriptStruct* SparseClassDataStruct = Class->GetSparseClassDataStruct();
	if (SparseClassDataStruct)
	{
		// Off the game thread we cannot create the sparse class data; if it is not already present, ask the caller
		// to defer so it can be resolved on the game thread.
		const void* SparseClassData = Class->GetSparseClassData(
			Context.CanCreateObjects() ? EGetSparseClassDataMethod::ArchetypeIfNull : EGetSparseClassDataMethod::DeferIfNull);
		if (!SparseClassData)
		{
			Context.SetPostLoadCouldComplete(false);
			return;
		}
	}

	for (TFieldIterator<FProperty> PropertyIt(Class); PropertyIt; ++PropertyIt)
	{
		PostLoadAssetRegistryTagProperty(*PropertyIt, Context);
	}

	if (SparseClassDataStruct)
	{
		for (TFieldIterator<FProperty> PropertyIt(SparseClassDataStruct); PropertyIt; ++PropertyIt)
		{
			PostLoadAssetRegistryTagProperty(*PropertyIt, Context);
		}
	}
}

int32 FTagUpgradeContext::GetCustomVersion(const FGuid& Key) const
{
	int32 Index = Algo::BinarySearchBy(SortedCustomVersions, Key, [](const FPackageCustomVersion& Version)
		{
			return Version.Key;
		});
	if (Index != INDEX_NONE)
	{
		return SortedCustomVersions[Index].Version;
	}
	return INDEX_NONE;
}

bool FTagUpgrader::ShouldRunForPackage(const FTagUpgradeContext& Context) const
{
	// File-version gate: skip once the package was saved at or past the version this upgrader targets (it has since
	// been resaved with normalized tags). A default/invalid version compares as older, so it never skips here.
	if (Context.GetFileVersionUE() >= RunForPackagesSavedBefore)
	{
		return false;
	}
	// Custom-version gate: skip once the package references the gated custom version at or past the threshold.
	if (VersionGuid.IsValid() && Context.GetCustomVersion(VersionGuid) >= RunIfVersionBelow)
	{
		return false;
	}
	return true;
}

FTagUpgraderRegistry& FTagUpgraderRegistry::Get()
{
	static FTagUpgraderRegistry Instance;
	return Instance;
}

void FTagUpgraderRegistry::Register(const FTagUpgrader& Upgrader)
{
	checkf(!Upgrader.ClassPath.IsNull(), TEXT("Cannot register a tag upgrader with a null class path."));
	checkf(Upgrader.UpgradeFn != nullptr, TEXT("Cannot register a null tag upgrader for class '%s'."), *Upgrader.ClassPath.ToString());

	TScopeLock WriteLock(Lock);
	TArray<FTagUpgrader>& Upgraders = UpgradersByClass.FindOrAdd(Upgrader.ClassPath);
	bool bReplaced = false;
	for (FTagUpgrader& Existing : Upgraders)
	{
		if (Existing.UpgradeFn == Upgrader.UpgradeFn && Existing.VersionGuid == Upgrader.VersionGuid)
		{
			Existing = Upgrader;
			bReplaced = true;
			break;
		}
	}
	if (!bReplaced)
	{
		Upgraders.Add(Upgrader);
	}
}

bool PackageMayNeedReflectionBasedTagFixup(FPackageFileVersion PackageFileVersionUE)
{
	// Tag upgrades via ThreadedPostLoadAssetRegistryTagsOverride was added prior to TRACK_OBJECT_EXPORT_IS_INHERITED, so anything >= that version has 
	// been resaved with normalized tags. A default/invalid version compares as older, so it is treated conservatively as possibly needing the fixup.
	return PackageFileVersionUE < EUnrealEngineObjectUE5Version::TRACK_OBJECT_EXPORT_IS_INHERITED;
}

void FTagUpgraderRegistry::FindForClass(FTopLevelAssetPath ClassPath, TArray<FTagUpgrader>& OutUpgraders) const
{
	TSharedLock ReadLock(Lock);
	if (const TArray<FTagUpgrader>* Found = UpgradersByClass.Find(ClassPath))
	{
		OutUpgraders.Append(*Found);
	}
}

bool FTagUpgraderRegistry::HasAnyUpgraders() const
{
	TSharedLock ReadLock(Lock);
	return UpgradersByClass.Num() > 0;
}

} // namespace UE::AssetRegistry

#endif // WITH_EDITOR
