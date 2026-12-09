// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assembly/CharacterEditAssemblyToolState.h"

#include "MetaHumanCollectionPipeline.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditAssemblyToolState)

bool FCharacterEditAssemblyToolState::IsValid() const
{
	return !PipelinesPerClass.IsEmpty();
}

FString FCharacterEditAssemblyToolState::ToString() const
{
	return FString::Format(TEXT("SelectedPipelineClass='{0}', PipelinesPerClass.Num()={1}, AppearanceName='{2}', bBakeMaterials={3}, UnpackFolderPath='{4}'"),
		{ SelectedPipelineClass ? SelectedPipelineClass->GetName() : TEXT("(none)"),
		  FString::FromInt(PipelinesPerClass.Num()),
		  AppearanceName.IsNone() ? TEXT("(none)") : AppearanceName.ToString(),
		  bBakeMaterials ? TEXT("true") : TEXT("false"),
		  UnpackFolderPath.IsEmpty() ? TEXT("(default)") : UnpackFolderPath });
}
