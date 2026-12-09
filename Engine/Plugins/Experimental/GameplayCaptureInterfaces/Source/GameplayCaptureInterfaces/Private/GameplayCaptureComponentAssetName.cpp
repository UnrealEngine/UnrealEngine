// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayCaptureComponentAssetName.h"

#include "Components/ActorComponent.h"
#include "Components/AudioComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "FXSystemAsset.h"
#include "FXSystemComponent.h"
#include "Sound/SoundBase.h"

namespace UE::GameplayCapture
{
FString GetComponentAssetName(const UActorComponent& InComponent)
{
	const UObject* Asset = nullptr;
	if (const USkinnedMeshComponent* const SkinnedMeshComponent = Cast<USkinnedMeshComponent>(&InComponent))
	{
		Asset = SkinnedMeshComponent->GetSkinnedAsset();
	}
	else if (const UStaticMeshComponent* const StaticMeshComponent = Cast<UStaticMeshComponent>(&InComponent))
	{
		Asset = StaticMeshComponent->GetStaticMesh();
	}
	else if (const UFXSystemComponent* const FXSystemComponent = Cast<UFXSystemComponent>(&InComponent))
	{
		Asset = FXSystemComponent->GetFXSystemAsset();
	}
	else if (const UAudioComponent* const AudioComponent = Cast<UAudioComponent>(&InComponent))
	{
		Asset = AudioComponent->Sound;
	}

	return Asset ? Asset->GetName() : FString();
}
}
