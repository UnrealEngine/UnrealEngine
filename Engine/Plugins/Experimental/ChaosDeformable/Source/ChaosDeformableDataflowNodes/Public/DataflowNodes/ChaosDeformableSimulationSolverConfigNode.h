// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataflowNodes/ChaosDeformableSimulationBaseConfigNode.h"
#include "ChaosDeformableSimulationSolverConfigNode.generated.h"


/**
 * Per-LOD solver settings block. Each active entry authors the full block for its target LOD;
 * LODs without one resolve from the cloth-imported settings or inherit the previous LOD.
 */
USTRUCT()
struct FChaosDeformableSolverConfigLODEntry
{
	GENERATED_BODY()

	/** LOD targeted by this entry; entries beyond the built asset's LOD count are ignored (see the asset build log). */
	UPROPERTY(EditAnywhere, Category = "LOD", meta = (UIMin = "0", UIMax = "10", ClampMin = "0", ClampMax = "100"))
	int32 LODIndex = 0;

	/** Inactive entries are skipped, letting this LOD resolve from the cloth-imported settings or the previous LOD. */
	UPROPERTY(EditAnywhere, Category = "LOD")
	bool bActive = true;

	/**
	 * The number of time step dependent solver iterations. This sets iterations at 60fps.
	 * NumIterations can never be bigger than MaxNumIterations.
	 * At lower fps up to MaxNumIterations may be used instead. At higher fps as low as one single iteration might be used.
	 * Higher number of iterations will increase the stiffness of all constraints and improve convergence, but will also increase the CPU cost of the simulation.
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (UIMin = "1", UIMax = "10", ClampMin = "0", ClampMax = "100", InteractorName = "NumIterations"))
	int32 NumIterations = 1;

	/**
	 * The maximum number of solver iterations.
	 * This is the upper limit of the number of iterations set in solver, when the frame rate is lower than 60fps.
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (UIMin = "1", UIMax = "10", ClampMin = "1", ClampMax = "100", InteractorName = "MaxNumIterations"))
	int32 MaxNumIterations = 6;

	/**
	 * The number of solver substeps.
	 * This will increase the precision of the collision inputs and help with constraint resolutions but will increase the CPU cost.
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (UIMin = "1", UIMax = "10", ClampMin = "1", ClampMax = "100", InteractorName = "NumSubsteps"))
	int32 NumSubsteps = 1;

	/**
	 * Enable dynamic substepping.
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (InlineEditConditionToggle))
	bool bEnableDynamicSubstepping = false;

	/**
	 * Choose the number of substeps based on a target substep delta time in milliseconds. Substeps are clamped to [1, NumSubsteps].
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (UIMin = "1", UIMax = "30", ClampMin = "0", ClampMax = "1000", EditCondition = "bEnableDynamicSubstepping", InteractorName = "DynamicSubstepDeltaTime"))
	float DynamicSubstepDeltaTime = 16.67f;

	/**
	* Enable setting separate SelfCollisionSubsteps. Otherwise, self collisions will be detected every substep.
	*/
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (InteractorName = "EnableNumSelfCollisionSubsteps"))
	bool bEnableNumSelfCollisionSubsteps = false;

	/**
	 * Set a separate number of self collision substeps. Lower this number to increase speed at the expense of lower self collision accuracy.
	 * Actual value always clamped between [1, NumSubsteps].
	 */
	UPROPERTY(EditAnywhere, Category = "Simulation", meta = (UIMin = "1", UIMax = "10", ClampMin = "1", ClampMax = "100", EditCondition = "bEnableNumSelfCollisionSubsteps", InteractorName = "NumSelfCollisionSubsteps"))
	int32 NumSelfCollisionSubsteps = 1;
};

/** Deformable solver properties configuration node. */
USTRUCT(Meta = (DataflowDeformable))
struct FChaosDeformableSimulationSolverConfigNode final : public FChaosDeformableSimulationBaseConfigNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosDeformableSimulationSolverConfigNode, "DeformableSimulationSolverConfig", "Deformable", "Deformable Simulation Solver Config")

public:

	FChaosDeformableSimulationSolverConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ LOD-invariant settings: bound at solver init, so they apply to every LOD

	/** Enable the position-based nonlinear Gauss-Seidel solver instead of the existing XPBD.*/
	UPROPERTY(EditAnywhere, Category = "Position-based Nonlinear Gauss Seidel Solver", meta = (DisplayName = "Use Gauss Seidel Solver", InteractorName = "UseGaussSeidelConstraints"))
	bool bUseGaussSeidelConstraints = false;

	/** Run quasistatic simulation. Without the Gauss-Seidel solver, gravity and external forces are ignored. */
	UPROPERTY(EditAnywhere, Category = "Position-based Nonlinear Gauss Seidel Solver", meta = (InteractorName = "DoQuasistatics"))
	bool bDoQuasistatics = false;

	/** Enable successive over-relaxation acceleration technique for PBNG solver. */
	UPROPERTY(EditAnywhere, Category = "Position-based Nonlinear Gauss Seidel Solver", meta = (InteractorName = "AccelerateSolverUsingSOR", EditCondition = "bUseGaussSeidelConstraints"))
	bool bAccelerateSolverUsingSOR = true;

	/** Successive over-relaxation factor used when SOR acceleration is enabled. Increase for solver acceleration and decrease for solver stability. */
	UPROPERTY(EditAnywhere, Category = "Position-based Nonlinear Gauss Seidel Solver", meta = (InteractorName = "OmegaSOR", EditCondition = "bAccelerateSolverUsingSOR"))
	float OmegaSOR = 1.6f;

	/**
	 * Force the cloth stretch models onto the corotated codimensional constraint under the Gauss-Seidel solver, converting the authored XPBD stretch stiffness.
	 * The corotated model is isotropic: anisotropic weft/bias stiffnesses and the additive anisotropic springs are ignored, and PBD stretch configs stay unsupported.
	 */
	UPROPERTY(EditAnywhere, Category = "Position-based Nonlinear Gauss Seidel Solver", meta = (InteractorName = "UseGSCorotatedCodimensionalStretch", EditCondition = "bUseGaussSeidelConstraints"))
	bool bUseGSCorotatedCodimensionalStretch = false;

	/** When enabled, use the configured gravity below instead of the world's gravity for this solver. Per-cloth UseGravityOverride still takes precedence over this. */
	UPROPERTY(EditAnywhere, Category = "Gravity", meta = (InlineEditConditionToggle, InteractorName = "UseSolverGravityOverride"))
	bool bUseSolverGravityOverride = false;

	UPROPERTY(EditAnywhere, Category = "Gravity", meta = (EditCondition = "bUseSolverGravityOverride", InteractorName = "SolverGravityOverride"))
	FVector SolverGravityOverride = FVector(0.f, 0.f, -980.f);

	/** When enabled, every deformable in this solver collides with an infinite floor plane at world Z = 0. */
	UPROPERTY(EditAnywhere, Category = "Collision", meta = (InteractorName = "UseFloor"))
	bool bUseFloor = false;

	/**
	 * Per-LOD solver settings. Each active entry authors the full settings block for its target LOD.
	 * LODs without an active entry use the settings imported from the first input cloth asset that authored
	 * solver settings for that LOD, then inherit the previous LOD, then fall back to code defaults.
	 */
	UPROPERTY(EditAnywhere, Category = "Per LOD Simulation", meta = (DisplayName = "LOD Configs"))
	TArray<FChaosDeformableSolverConfigLODEntry> LODConfigs;

	virtual void AddLODInvariantProperties(FPropertyHelper& PropertyHelper) const override;
	virtual void AddLODProperties(FPropertyHelper& PropertyHelper, int32 LODIndex) const override;
	virtual int32 GetNumAuthoredLODs() const override;
};
