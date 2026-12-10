// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterVisualizationHandler.h"

#include "Engine/World.h"
#include "MassCharacterSubsystem.h"
#include "MassCharacterTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterVisualizationHandler)

FSkinnedMeshInstanceVisualizationDescHandle UMassCharacterVisualizationHandler::ResolveVisualizationDesc(TNotNull<UWorld*> World, const UObject* KeyData, EMassCharacterVisualizationStatus& OutStatus) const
{
	FSkinnedMeshInstanceVisualizationDescHandle Result;

	const UMassCharacterISKMDataAsset* DataAsset = Cast<UMassCharacterISKMDataAsset>(KeyData);
	UMassCharacterSubsystem* CharacterSubsystem = World->GetSubsystem<UMassCharacterSubsystem>();
	if (DataAsset && CharacterSubsystem)
	{
		Result = CharacterSubsystem->FindOrAddDescHandleForDataAsset(DataAsset);
	}
	
	OutStatus = Result.IsValid() ? EMassCharacterVisualizationStatus::Resolved : EMassCharacterVisualizationStatus::Failed;
	return Result;
}
