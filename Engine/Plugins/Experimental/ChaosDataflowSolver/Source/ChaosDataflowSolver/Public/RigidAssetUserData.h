// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "CoreMinimal.h"
#include "RigidPhysics/RigidBody.h"

#include "RigidAssetUserData.generated.h"


UCLASS(meta=(Experimental), MinimalAPI, NotBlueprintable, HideCategories = (Object))
class URigidAssetUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	TArray<UE::Physics::FRigidBodyHandle> Bodies;
};