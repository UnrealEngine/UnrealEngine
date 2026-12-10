// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Perception/AISenseEvent.h"
#include "Perception/AISense_Team.h"
#include "AISenseEvent_Team.generated.h"

/** Reportable form of FAITeamStimulusEvent: Broadcaster tells its team's listeners within Range where Enemy was last seen. */
UCLASS(MinimalAPI)
class UAISenseEvent_Team : public UAISenseEvent
{
	GENERATED_BODY()

public:
	/** Actor sharing the information. Its team receives the stimulus, and Range is measured from its location. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sense")
	TObjectPtr<AActor> Broadcaster;

	/** Actor the stimulus is about. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sense")
	TObjectPtr<AActor> Enemy;

	/** Location the stimulus reports for Enemy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sense")
	FVector LastKnownLocation = FVector::ZeroVector;

	/** Listeners on Broadcaster's team further than this from Broadcaster don't receive the stimulus. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sense", meta = (ClampMin = 0, UIMin = 0, Units = "Centimeters"))
	float Range = 0.f;

	/** Age the stimulus starts with, so listeners can age out second-hand information sooner. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sense", meta = (ClampMin = 0, UIMin = 0, Units = "Seconds"))
	float InformationAge = 0.f;

	/** Strength of the stimulus listeners receive. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sense", meta = (ClampMin = 0, UIMin = 0))
	float Strength = 1.f;

	AIMODULE_API virtual FAISenseID GetSenseID() const override;

	/** False when Broadcaster or Enemy is null. */
	AIMODULE_API virtual bool CanBeReported(FString& OutError) const override;

	AIMODULE_API FAITeamStimulusEvent GetTeamEvent() const;
};
