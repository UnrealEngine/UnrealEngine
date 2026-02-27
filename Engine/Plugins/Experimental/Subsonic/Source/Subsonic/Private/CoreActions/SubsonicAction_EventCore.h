// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "GameplayTagContainer.h"
#include "Misc/CoreMiscDefines.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"

#include "SubsonicAction_EventCore.generated.h"


namespace UE::Subsonic
{
	UENUM()
	enum class EEventResolutionRule : uint8
	{
		First,
		Last,
		Random,
		Index
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Delay Event")
	struct FSubsonicEventAction_DelayEvent : public FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_DelayEvent() = default;

		virtual void Execute(const FSubsonicExecutor& InExecutor, const UE::Subsonic::FActionHandle& InHandle) const override;

		// Identifier used to cancel or replace delay in progress.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action")
		FName DelayName = "Delay01";

		// Event to execute after the given delay.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action")
		FGameplayTag EventName;

		// Executes the given event by the prescribed amount.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Action")
		float Delay = 1.0f;
	};
} // namespace UE::Subsonic