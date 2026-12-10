// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoadingRules/EntityMetaDataScanLoadingRules.h"

#include "EntityMetaDataPackageScan.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Misc/PackageName.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EntityMetaData
{

bool HierarchyLoadingRules::GetEntityClassOnLoad(const FSoftObjectPath& InEntityPath, const FTopLevelAssetPath& InClassPath, FTopLevelAssetPath& OutClassPath, bool& bOutRenamedOnLoad)
{
	OutClassPath = InClassPath;
	bOutRenamedOnLoad = false;
	// The export's own name: the last element of the entity's path (the asset name for a top-level asset)
	const FString ObjectName = FPackageName::ObjectPathToObjectName(InEntityPath.ToString());
	if (InClassPath.IsNull() || ObjectName.StartsWith(DEFAULT_OBJECT_PREFIX))
	{
		return true;
	}
	bool bDropped = false;
	const FTopLevelAssetPath OnLoad = Record::GetExportClassPathOnLoad(InClassPath, bDropped);
	if (bDropped)
	{
		return false;
	}
	// A class redirect with value changes renames the export (LinkerLoad.cpp FixupExportMap), under the class the export table names
	FName NewName;
	if (Record::FindExportRenameOnLoad(InClassPath, FName(*ObjectName), NewName))
	{
		if (NewName.IsNone())
		{
			return false;
		}
		bOutRenamedOnLoad = true;
	}
	OutClassPath = OnLoad;
	return true;
}

bool HierarchyLoadingRules::FindPrefabRedirectorDestination(const FString& InFilename, const FTopLevelAssetPath& InClassPath, bool bInPackageHoldsNoClass, FTopLevelAssetPath& OutDestination)
{
	bool bFollowRedirector = bInPackageHoldsNoClass;
	FSoftObjectPath Destination;
	if (!bFollowRedirector || !ReadRedirectorDestination(InFilename, InClassPath.GetAssetName(), Destination) || Destination.GetAssetPath() == InClassPath)
	{
		return false;
	}
	OutDestination = Destination.GetAssetPath();
	return true;
}

bool HierarchyLoadingRules::IsLoadedWithoutCompileOnLoad(uint32 InPackageFlags)
{
	return (InPackageFlags & PKG_FilterEditorOnly) != 0;
}

} // namespace UE::EntityMetaData
