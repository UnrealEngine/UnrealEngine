// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationGroup.h"

#include "MaterialValidationLibrary.h"
#include "Misc/PackageName.h"
#include "UObject/DevObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidationGroup)

/** Custom serialization version for MaterialValidationGroup. */
struct FMaterialValidationGroupObjectVersion
{
	enum Type
	{
		// Before any version changes were made.
		BeforeCustomVersionWasAdded = 0,
		// Added base material overrides into permutation hash calculation.
		UpdatedPermutationHash,
		// Refined base material overrides to those that are relevant for shader permutations.
		UpdatedPermutationHash2,

		// New versions can be added above this line.
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	// The GUID for this custom version number
	const static FGuid GUID;

	FMaterialValidationGroupObjectVersion() = delete;
};

const FGuid FMaterialValidationGroupObjectVersion::GUID(0x0D03FD52, 0xBF174EAE, 0x89C8DE2A, 0x98BF53FE);
static FDevVersionRegistration GRegisterAtomFrameworkObjectVersion(FMaterialValidationGroupObjectVersion::GUID, FMaterialValidationGroupObjectVersion::LatestVersion, TEXT("MaterialValidationGroup"));

void UMaterialValidationGroup::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar.UsingCustomVersion(FMaterialValidationGroupObjectVersion::GUID);

	if (Ar.IsLoading() && Ar.CustomVer(FMaterialValidationGroupObjectVersion::GUID) < FMaterialValidationGroupObjectVersion::UpdatedPermutationHash2)
	{
		// Clear invalidated data.
		Materials.Reset();
	}
}

// Path picker returns absolute paths. Convert to package paths such as /Game/...
static void ConvertPaths(TArrayView<FDirectoryPath> Paths)
{
	for (FDirectoryPath& Path : Paths)
	{
		FString PackagePath;
		if (FPackageName::TryConvertFilenameToLongPackageName(Path.Path, PackagePath))
		{
			Path.Path = PackagePath;
		}
	}
}

void UMaterialValidationGroup::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property && PropertyChangedEvent.MemberProperty)
	{
		if (PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterialValidationGroup, MaterialPaths))
		{
			ConvertPaths(MaterialPaths);
		}
		else if (PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterialValidationGroup, MaterialExcludePaths))
		{
			ConvertPaths(MaterialExcludePaths);
		}
	}
}

void UMaterialValidationGroup::RemoveMissing()
{
	UMaterialValidationLibrary::RemoveMissingMaterialsFromGroup(this);
}

void UMaterialValidationGroup::UpdateFromPaths()
{
	UMaterialValidationLibrary::AddMaterialsFromGroupDirectoryPaths(this);
}

void UMaterialValidationGroup::Update()
{
	UMaterialValidationLibrary::UpdateAllMaterialsInGroup(this);
}
