// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "RegionAffiliationAsset.h"
#include "RegionAffiliationAssetCustomVersion.h"

#include "ArchiveMemoryStream.h"
#include "FMemoryResource.h"

DEFINE_LOG_CATEGORY(LogRegionAffiliationAsset);

URegionAffiliationAsset::URegionAffiliationAsset()
{

}

int32 URegionAffiliationAsset::GetRegionCount() const
{
	// The reader is null when no .raf has been assigned or its data failed to load.
	return RegionAffiliationReader.IsValid() ? static_cast<int32>(RegionAffiliationReader->GetRegionNum()) : 0;
}

FString URegionAffiliationAsset::GetRegionName(int32 RegionIndex) const
{
	if (!RegionAffiliationReader.IsValid())
	{
		return FString();
	}
	return RegionAffiliationReader->getRegionName(static_cast<uint16>(RegionIndex));
}

const TSharedPtr<FRegionAffiliationReader>& URegionAffiliationAsset::getRegionAffiliationReaderPtr() {
	return RegionAffiliationReader;
}

void URegionAffiliationAsset::SetRegionAffiliationPtr(TSharedPtr<FRegionAffiliationReader> RegionAffiliationReaderPtr)
{
	FWriteScopeLock RAFScopeLock{ UpdateLock };
	RegionAffiliationReader = RegionAffiliationReaderPtr;
}

void URegionAffiliationAsset::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FRegionAffiliationAssetCustomVersion::GUID);

	FWriteScopeLock RAFScopeLock{ UpdateLock };

	if (Ar.CustomVer(FRegionAffiliationAssetCustomVersion::GUID) >= FRegionAffiliationAssetCustomVersion::BeforeCustomVersionWasAdded)
	{
		if (Ar.IsLoading())
		{
			RegionAffiliationReader = MakeShared<FRegionAffiliationReader>(Ar);
		}

		if (Ar.IsSaving())
		{
			if (RegionAffiliationReader.IsValid()) {
				RegionAffiliationReader->Serialize(Ar);
			}
		}
	}
	
}