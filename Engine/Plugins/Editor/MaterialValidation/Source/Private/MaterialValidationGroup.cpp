// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationGroup.h"

#include "MaterialValidationLibrary.h"
#include "Misc/PackageName.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidationGroup)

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
