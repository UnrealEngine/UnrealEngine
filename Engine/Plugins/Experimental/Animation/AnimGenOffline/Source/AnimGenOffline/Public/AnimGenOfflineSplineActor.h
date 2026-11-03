// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CineCameraRigRail.h"
#include "AnimGenOfflineSplineActor.generated.h"

#define UE_API ANIMGENOFFLINE_API

class UCineSplineComponent;

UCLASS(MinimalAPI)
class AAnimGenOfflineSplineActor final : public ACineCameraRigRail
{
	GENERATED_BODY()

public:
	UE_API AAnimGenOfflineSplineActor(const FObjectInitializer& ObjectInitializer);

	UE_API UCineSplineComponent* GetSplineComponent() const;
};

#undef UE_API
