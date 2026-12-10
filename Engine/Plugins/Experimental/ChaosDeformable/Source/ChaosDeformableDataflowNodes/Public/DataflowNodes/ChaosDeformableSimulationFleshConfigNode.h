// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosClothAsset/SimulationBaseConfigNode.h"
#include "ChaosDeformableSimulationFleshConfigNode.generated.h"


// Base method used to drive muscle activation in the deformable solver; the animation-curve override can layer on top.
UENUM()
enum class EDeformableMuscleActivationMode : uint8
{
	// Muscles are not driven by a base mode (activation stays at zero unless the curve override is enabled).
	None,
	// Activation is driven by origin-insertion length.
	LengthBased,
	// Activation is solved from the animated pose via inverse dynamics (requires fiber streamlines and peak isometric tension).
	InverseDynamics
};

/** Deformable muscle-activation authoring, lowered to the solver's bool property keys in AddProperties. */
USTRUCT()
struct FDeformableMuscleActivationConfig
{
	GENERATED_BODY()

	// Base method used to drive muscle activation; the curve override below layers on top.
	UPROPERTY(EditAnywhere, Category = "Muscle Activation")
	EDeformableMuscleActivationMode MuscleActivationMode = EDeformableMuscleActivationMode::None;

	// Override (or layer) muscle activation with animation curves on top of the base mode.
	UPROPERTY(EditAnywhere, Category = "Muscle Activation")
	bool bOverrideMuscleActivationWithAnimatedCurves = false;

	// Clamp inverse-solved activations to [0,1]; if false they are only constrained to be non-negative.
	UPROPERTY(EditAnywhere, Category = "Muscle Activation", meta = (EditCondition = "MuscleActivationMode == EDeformableMuscleActivationMode::InverseDynamics", EditConditionHides))
	bool bClampInverseActivationToOne = true;

	bool GetDoLengthBasedMuscleActivation() const { return MuscleActivationMode == EDeformableMuscleActivationMode::LengthBased; }
	bool GetDoInverseMuscleActivation() const { return MuscleActivationMode == EDeformableMuscleActivationMode::InverseDynamics; }
};


// Constitutive model of the flesh tetrahedra; models the active solver doesn't support fall back to Corotated with a warning
UENUM()
enum class EDeformableTetrahedralModel : uint8
{
	// Fixed corotated, supported by both solvers.
	Corotated,
	// Corotated blending the full and incremental XPBD corrections.
	BlendedCorotated UMETA(DisplayName = "Blended Corotated (XPBD solver only)"),
	// Neohookean.
	Neohookean UMETA(DisplayName = "Neohookean (Gauss-Seidel solver only)")
};

/** Deformable per-asset flesh configuration node. */
USTRUCT(Meta = (DataflowDeformable))
struct FChaosDeformableSimulationFleshConfigNode final : public FChaosClothAssetSimulationBaseConfigNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosDeformableSimulationFleshConfigNode, "DeformableSimulationFleshConfig", "Deformable", "Deformable Simulation Flesh Config")

public:

	FChaosDeformableSimulationFleshConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	/** Constitutive model of the tetrahedra. */
	UPROPERTY(EditAnywhere, Category = "Material")
	EDeformableTetrahedralModel TetrahedralModel = EDeformableTetrahedralModel::Corotated;

	/**
	 * Blend between the incremental XPBD correction (0) and the full fixed point correction (1), as in B-PXPBD (Chen et al. 2023, whose zeta is 1 minus this value).
	 * Values above 0 become unstable for stiff materials (roughly when this value * stiffness * dt^2 / mass exceeds 1); keep 0 for production flesh stiffness.
	 */
	UPROPERTY(EditAnywhere, Category = "Material", meta = (ClampMin = "0", ClampMax = "1", EditCondition = "TetrahedralModel == EDeformableTetrahedralModel::BlendedCorotated", EditConditionHides))
	float BlendedZeta = 0.f;

	/** Muscle activation switches. */
	UPROPERTY(EditAnywhere, Category = "Muscle Activation", meta = (ShowOnlyInnerProperties))
	FDeformableMuscleActivationConfig SolverMuscleActivation;

	virtual void AddProperties(FPropertyHelper& PropertyHelper) const override;
};
