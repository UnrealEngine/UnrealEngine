// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetRegistry/PackageStructuredMetadataReader.h"

#include "AssetRegistry/PackageReader.h"
#include "UObject/PackageStructuredMetadataFormat.h"

namespace UE::PackageStructuredMetadata
{

bool OpenReader(FPackageReader& PackageReader, FReader& OutReader)
{
	FPackageSource Source;
	Source.Archive = &PackageReader;
	Source.Summary = &PackageReader.GetPackageFileSummary();
	Source.OffsetTable = &PackageReader.GetOffsetTable();
	if (!Source.OffsetTable->Find(SpotName))
	{
		// No section: skip reading the tables
		return OutReader.Open(Source);
	}
	FString LongPackageName;
	if (PackageReader.TryGetLongPackageName(LongPackageName))
	{
		Source.PackageName = FName(*LongPackageName);
	}
	return PackageReader.GetNamesView(Source.Names) && PackageReader.GetImportsView(Source.ImportMap) && PackageReader.GetExportsView(Source.ExportMap)
		&& PackageReader.GetSoftObjectPathsView(Source.SoftObjectPaths) && OutReader.Open(Source);
}

} // namespace UE::PackageStructuredMetadata
