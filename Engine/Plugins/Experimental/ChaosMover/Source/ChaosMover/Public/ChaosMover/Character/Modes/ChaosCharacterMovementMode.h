// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovementMode.h"

#include "ChaosCharacterMovementMode.generated.h"

namespace Chaos
{
	class FCharacterGroundConstraintSettings;
}

/**
 * Base class for all Chaos character movement modes
 */
UCLASS(Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class CHAOSMOVER_API UChaosCharacterMovementMode : public UBaseMovementMode
{
	GENERATED_BODY()

public:
	UChaosCharacterMovementMode(const FObjectInitializer& ObjectInitializer);

	virtual void OnRegistered(const FName ModeName) override;
	virtual void OnUnregistered() override;

	// Update the constraint settings with the data defined by this mode
	virtual void UpdateConstraintSettings(Chaos::FCharacterGroundConstraintSettings& ConstraintSettings) const;

	float GetTargetHeight() const
	{
		return TargetHeight;
	}

	void SetTargetHeightOverride(float InTargetHeight);
	void ClearTargetHeightOverride();

	float GetQueryRadius() const
	{
		return QueryRadius;
	}

	void SetQueryRadiusOverride(float InQueryRadius);
	void ClearQueryRadiusOverride();

	bool ShouldCharacterRemainUpright() const
	{
		return bShouldCharacterRemainUpright;
	}

	TObjectPtr<const class USharedChaosCharacterMovementSettings> SharedSettings;

protected:
	// Maximum force the character can apply to reach the motion target
	UPROPERTY(EditAnywhere, Category = "Constraint Settings", meta = (ClampMin = "0", UIMin = "0", ForceUnits = "Newtons"))
	float RadialForceLimit = 1500.0f;

	// Maximum torque the character can apply to rotate in air about the vertical axis
	UPROPERTY(EditAnywhere, Category = "Constraint Settings", meta = (ClampMin = "0", UIMin = "0", ForceUnits = "NewtonMeters"))
	float TwistTorqueLimit = 1000.0f;

	// Maximum torque the character can apply to remain upright
	UPROPERTY(EditAnywhere, Category = "Constraint Settings", meta = (ClampMin = "0", UIMin = "0", ForceUnits = "NewtonMeters"))
	float SwingTorqueLimit = 3000.0f;

	// Controls whether the character capsule is forced to remain upright
	UPROPERTY(EditAnywhere, Category = "Constraint Settings")
	bool bShouldCharacterRemainUpright = true;

	/**
	 * Optional override target height for the character (the desired distance from the center of the capsule to the floor).
	 * If left blank, the -Z offset of the owning character's skeletal mesh comp will be used automatically.
	 */
	UPROPERTY(EditAnywhere, Category = "Constraint Settings", meta = (ClampMin = "0", UIMin = "0", ForceUnits = "cm"))
	TOptional<float> TargetHeightOverride;

	// Radius used for ground queries
	UPROPERTY(EditAnywhere, Category = "Query Settings", meta = (ClampMin = "0", UIMin = "0", ForceUnits = "cm"))
	TOptional<float> QueryRadiusOverride;

private:
	float TargetHeight = 95.0f;
	float QueryRadius = 30.0f;
};