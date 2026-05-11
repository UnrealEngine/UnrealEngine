// Copyright Epic Games, Inc. All Rights Reserved.

#include "Interfaces/IAssetProcessor.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/Guid.h"

namespace UE::SemanticSearch
{

bool IAssetProcessor::GenerateAssetHash(const FAssetData& Asset, FMemoryHasherBlake3& InHasher) const
{
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		return false;
	}

	if (Asset.HasAnyPackageFlags(PKG_Cooked))
	{
		return false;
	}

	FAssetPackageData AssetPackageData;
	if (IAssetRegistry::GetChecked().TryGetAssetPackageData(Asset.PackageName, AssetPackageData) != AssetRegistry::EExists::Exists)
	{
		return false;
	}

	const FGuid DerivedDataGuid = GetProcessorGuid();

	// Safe — we know the hasher won't modify it
	InHasher << const_cast<FGuid&>(DerivedDataGuid);

	FName PackageName(Asset.PackageName);
	InHasher << PackageName;

	FName AssetName(Asset.AssetName);
	InHasher << AssetName;

	FIoHash PackageHash = AssetPackageData.GetPackageSavedHash();
	InHasher << PackageHash;

	int32 Revision = GetRevision();
	InHasher << Revision;

	return true;
}

}
