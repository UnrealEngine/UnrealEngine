// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PackageStructuredMetadataTestAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PackageStructuredMetadataTestAsset)

#if WITH_TESTS

#include "Serialization/Archive.h"
#include "Serialization/CustomVersion.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/AutomationObjectVersion.h"
#include "UObject/PackageStructuredMetadata.h"

const FGuid FPackageStructuredMetadataTestAssetCustomVersion::GUID(0x66D6ADB3, 0x64174D17, 0x9F5A2D0D, 0x4BFA8EF3);
static FCustomVersionRegistration GRegisterPackageStructuredMetadataTestAssetCustomVersion(
	FPackageStructuredMetadataTestAssetCustomVersion::GUID, 1, TEXT("PackageStructuredMetadataTestAsset"));

bool FPackageStructuredMetadataTestAssetOwnVersion::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPackageStructuredMetadataTestAssetCustomVersion::GUID);
	Ar << Value;
	return true;
}

bool FPackageStructuredMetadataTestAssetVersionedDesc::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FAutomationObjectVersion::GUID);
	Ar << Value;
	return true;
}

#if WITH_EDITORONLY_DATA
void UPackageStructuredMetadataTestAsset::GetPackageStructuredMetadata(FPackageStructuredMetadataContext& Context)
{
	Super::GetPackageStructuredMetadata(Context);
	const UPackageStructuredMetadataTestAsset* Asset = CastChecked<UPackageStructuredMetadataTestAsset>(Context.GetObject());
	if (!Asset->bAddNothing)
	{
		Context.Add(Asset->Desc);
		Context.Add(Asset->Extra);
	}
	if (Asset->bAddUnrecordedVersion)
	{
		Context.Add(FPackageStructuredMetadataTestAssetUnrecordedVersion());
	}
	if (Asset->bAddReferences)
	{
		Context.Add(Asset->References);
	}
	if (Asset->bAddDescTwice)
	{
		// Different, to tell which one was kept
		FPackageStructuredMetadataTestAssetDesc SecondDesc = Asset->Desc;
		++SecondDesc.Int;
		Asset->NumRejectedAdds += Context.Add(SecondDesc) ? 0 : 1;
	}
	if (Asset->bRecordQueries)
	{
		FPackageStructuredMetadataTestQueryAnswers& Answers = Asset->QueryAnswers.Emplace();
		Answers.bAssetSaved = Context.IsSaved(Asset);
		Answers.bTransientSaved = Context.IsSaved(Asset->QueryTransient.Get());
		Answers.bClassSaved = Context.IsSaved(Asset->GetClass());
		Answers.bOtherPackageTransientSaved = Context.IsSaved(Asset->QueryOtherPackageTransient.Get());
	}
	if (Asset->UnsupportedStruct)
	{
		// The typed overload rejects a native Serialize at compile time
		FInstancedStruct Instance;
		Instance.InitializeAs(Asset->UnsupportedStruct);
		Asset->NumRejectedAdds += Context.Add(FConstStructView(Instance)) ? 0 : 1;
	}
}
#endif

#endif // WITH_TESTS
