// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationGroup.h"

#include "MaterialValidationLibrary.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidationGroup)

void UMaterialValidationGroup::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property)
	{
		if (PropertyChangedEvent.MemberProperty && PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterialValidationGroup, MaterialPaths))
		{
			for (FDirectoryPath& MaterialPath : MaterialPaths)
			{
				// Picker returns absolute paths. Convert to package paths such as /Game/...
				FString PackagePath;
				if (FPackageName::TryConvertFilenameToLongPackageName(MaterialPath.Path, PackagePath))
				{
					MaterialPath.Path = PackagePath;
				}
			}
		}
	}
}

void UMaterialValidationGroup::UpdateFromPaths()
{
	if (MaterialPaths.Num())
	{
		TArray<FString> Paths;
		Paths.Reserve(MaterialPaths.Num());
		for (FDirectoryPath Path : MaterialPaths)
		{
			Paths.Add(Path.Path);
		}
	
		UMaterialValidationLibrary::AddMaterialsDirectoriesToGroup(this, Paths, /*bInUpdatePermuatations*/false);
	}
}

void UMaterialValidationGroup::Update()
{
	UMaterialValidationLibrary::UpdateAllMaterialsInGroup(this);
}
