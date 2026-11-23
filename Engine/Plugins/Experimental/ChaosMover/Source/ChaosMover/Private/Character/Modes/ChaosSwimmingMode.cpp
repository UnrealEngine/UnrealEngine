// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/Character/Modes/ChaosSwimmingMode.h"

#include "ChaosMover/Character/Executors/ChaosCharacterAirExecutor.h"
#include "ChaosMover/Character/Settings/SharedChaosCharacterMovementSettings.h"
#include "ChaosMover/Character/Sources/ChaosCharacterSwimmingSource.h"
#include "ChaosMover/Character/Transitions/ChaosCharacterWaterCheck.h"
#include "MoverComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosSwimmingMode)

UChaosSwimmingMode::UChaosSwimmingMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	GameplayTags.AddTag(Mover_IsSwimming);

	SharedSettingsClasses.Add(USharedChaosCharacterMovementSettings::StaticClass());
	MoveSource   = CreateDefaultSubobject<UChaosCharacterSwimmingSource>(TEXT("SwimmingSource"));
	MoveExecutor = CreateDefaultSubobject<UChaosCharacterAirExecutor>(TEXT("AirExecutor"));

	Transitions.Add(CreateDefaultSubobject<UChaosCharacterWaterCheck>(TEXT("DefaultWaterCheck")));
}
