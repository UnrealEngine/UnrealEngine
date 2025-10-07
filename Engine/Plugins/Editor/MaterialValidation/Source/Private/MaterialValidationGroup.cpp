// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationGroup.h"

#include "MaterialValidationLibrary.h"
#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidationGroup)

void UMaterialValidationGroup::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property && PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterialValidationGroup, MaterialPaths))
	{
		// Picker returns absolute paths. If possible, convert to /Game/...
		for (FDirectoryPath& MaterialPath : MaterialPaths)
		{
			if (FPaths::IsUnderDirectory(MaterialPath.Path, FPaths::ProjectContentDir()))
			{
				FPaths::MakePathRelativeTo(MaterialPath.Path, *FPaths::ProjectContentDir());
				MaterialPath.Path.InsertAt(0, TEXT("/Game/"));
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
