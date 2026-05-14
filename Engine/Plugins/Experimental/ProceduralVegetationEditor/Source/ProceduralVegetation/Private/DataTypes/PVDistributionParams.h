// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Utils/PVFloatRamp.h"
#include "Helpers/PVPhyllotaxyHelper.h"

#include "Misc/EnumRange.h"

#include "PVDistributionParams.generated.h"

UENUM()
enum class EPVDistributionCondition : uint8
{
	Light,
	Scale,
	UpAlignment,
	Tip,
	Health,
	Height,
	Generation,
	Count UMETA(Hidden),
	None UMETA(Hidden),
};

ENUM_RANGE_BY_COUNT(EPVDistributionCondition, EPVDistributionCondition::Count)

USTRUCT()
struct FPVDistributionConditionInfluence
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (ClampMin = 0.0f, ClampMax = 1.0f, UIMin = 0.0f, UIMax = 1.0f, Tooltip = ""))
	float Weight = 1.0f;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (ClampMin = -1.0f, ClampMax = 1.0f, UIMin = -1.0f, UIMax = 1.0f, Tooltip = ""))
	float Offset = 0.0f;

	FString ToString() const
	{
		return FString::Printf(TEXT("Weight = %f, Offset = %f"), Weight, Offset);
	}
};

USTRUCT()
struct FPVDistributionConditionParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (ClampMin = 0.0f, ClampMax = 1.0f, UIMin = 0.0f, UIMax = 1.0f, Tooltip = ""))
	float CutoffThreshold = 0.3f;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (ClampMin = 1, ClampMax = 10, UIMin = 0, UIMax = 10, Tooltip = ""))
	int32 MinimumCandidates = 1;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateLight = false;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (EditCondition = "bActivateLight", Tooltip = ""))
	FPVDistributionConditionInfluence Light;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateScale = false;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (EditCondition = "bActivateScale", Tooltip = ""))
	FPVDistributionConditionInfluence Scale;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateUpAlignment = false;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (EditCondition = "bActivateUpAlignment", Tooltip = ""))
	FPVDistributionConditionInfluence UpAlignment;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateTip = false;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (EditCondition = "bActivateTip", Tooltip = ""))
	FPVDistributionConditionInfluence Tip;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateHealth = false;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (EditCondition = "bActivateHealth", Tooltip = ""))
	FPVDistributionConditionInfluence Health;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateHeight = false;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (EditCondition = "bActivateHeight", Tooltip = ""))
	FPVDistributionConditionInfluence Height;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	bool bActivateGeneration = false;

	UPROPERTY(EditAnywhere, Category = "ConditionSettings", meta = (EditCondition = "bActivateGeneration", Tooltip = ""))
	FPVDistributionConditionInfluence Generation;

	bool HasActiveCondition() const;

	bool IsActiveCondition(const EPVDistributionCondition InCondition) const;

	void SetConditionState(const EPVDistributionCondition InCondition, const bool InNewState);

	FPVDistributionConditionInfluence* GetInfluence(const EPVDistributionCondition InCondition);

	bool GetInfluence(const EPVDistributionCondition InCondition, FPVDistributionConditionInfluence& OutSettings) const;
};

UENUM()
enum class EPVAimVectorBlendAttribute : uint8
{
	PlantGradient,
	PlantGradientNormalized,
	BranchGradient,
	BranchGradientNormalized,
	WorldUpDot,
};

UENUM()
enum class EPVAimVectorType : uint8
{
	BranchUpFlatten,
	AxisFlatten,
	AxisAim,
	LightOptimal,
	LightAvoid
};

USTRUCT()
struct FPVAimVectorSettings
{
	GENERATED_BODY()

	FPVAimVectorSettings()
	{
		VectorRamp.InitializeLinearCurve();
	}

	UPROPERTY(EditAnywhere, Category="AimVectorSettings")
	bool bAffectTip = false;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings")
	EPVAimVectorBlendAttribute BlendAttribute = EPVAimVectorBlendAttribute::PlantGradient;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings")
	bool bDualVectors = false;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings", meta=(EditCondition="bDualVectors", EditConditionHides))
	EPVAimVectorType Vector1 = EPVAimVectorType::BranchUpFlatten;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings", meta=(DisplayName="Vector 1 Axis", EditCondition="bDualVectors && (Vector1 == EPVAimVectorType::AxisFlatten || Vector1 == EPVAimVectorType::AxisAim)", EditConditionHides))
	FVector3f Vector1Axis = FVector3f::UpVector;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings", meta=(DisplayName="Vector 1 Strength", ClampMin=0.0f, ClampMax=1.0f, EditCondition="bDualVectors", EditConditionHides))
	float Vector1Strength = 1.0f;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings")
	EPVAimVectorType Vector2 = EPVAimVectorType::BranchUpFlatten;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings", meta=(DisplayName="Vector 2 Axis", EditCondition="Vector2 == EPVAimVectorType::AxisFlatten || Vector2 == EPVAimVectorType::AxisAim", EditConditionHides))
	FVector3f Vector2Axis = FVector3f::UpVector;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings", meta=(DisplayName="Vector 2 Strength", ClampMin=0.0f, ClampMax=1.0f))
	float Vector2Strength = 1.0f;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp VectorRamp;
};

UENUM()
enum class EPVFaceVectorType : uint8
{
	Apical,
	Branch,
	AxisFlatten,
	AxisAim,
	LightOptimal,
	LightAvoid,
};

USTRUCT()
struct FPVFaceVectorSettings
{
	GENERATED_BODY()

	FPVFaceVectorSettings()
	{
		VectorRamp.InitializeLinearCurve();
	}

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings")
	bool bAffectTip = false;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings")
	EPVAimVectorBlendAttribute BlendAttribute = EPVAimVectorBlendAttribute::PlantGradient;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings")
	bool bDualVectors = false;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings", meta=(EditCondition="bDualVectors", EditConditionHides))
	EPVFaceVectorType Vector1 = EPVFaceVectorType::Apical;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings", meta=(DisplayName="Vector 1 Axis", EditCondition="bDualVectors && (Vector1 == EPVFaceVectorType::AxisFlatten || Vector1 == EPVFaceVectorType::AxisAim)", EditConditionHides))
	FVector3f Vector1Axis = FVector3f::UpVector;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings", meta=(DisplayName="Vector 1 Strength", ClampMin=0.0f, ClampMax=1.0f, EditCondition="bDualVectors", EditConditionHides))
	float Vector1Strength = 1.0f;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings")
	EPVFaceVectorType Vector2 = EPVFaceVectorType::Branch;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings", meta=(DisplayName="Vector 2 Axis", EditCondition="Vector2 == EPVFaceVectorType::AxisFlatten || Vector2 == EPVFaceVectorType::AxisAim", EditConditionHides))
	FVector3f Vector2Axis = FVector3f::UpVector;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings", meta=(ClampMin=0.0f, ClampMax=1.0f, DisplayName="Vector 2 Strength"))
	float Vector2Strength = 1.0f;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp VectorRamp;
};

USTRUCT()
struct FPVDistributionAimVectorSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="AimVectorSettings")
	bool bAutoAlignEnd = true;

	UPROPERTY(EditAnywhere, Category="AimVectorSettings")
	TArray<FPVAimVectorSettings> AimVectors;
};

USTRUCT()
struct FPVDistributionFaceVectorSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings")
	bool bAutoAlignEnd = true;

	UPROPERTY(EditAnywhere, Category="FaceVectorSettings")
	TArray<FPVFaceVectorSettings> FaceVectors;
};

UENUM()
enum class EPVRollPitchYawMode : uint8
{
	Roll  UMETA(DisplayName="Roll"),
	Pitch UMETA(DisplayName="Pitch"),
	Yaw   UMETA(DisplayName="Yaw"),
};

USTRUCT()
struct FPVRollPitchYawSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="RollPitchYawSettings")
	EPVRollPitchYawMode Mode = EPVRollPitchYawMode::Roll;

	UPROPERTY(EditAnywhere, Category="RollPitchYawSettings", meta=(ClampMin=-1.0f, ClampMax=1.0f))
	float MinStrength = 0.0f;

	UPROPERTY(EditAnywhere, Category="RollPitchYawSettings", meta=(ClampMin=-1.0f, ClampMax=1.0f))
	float MaxStrength = 0.0f;

	UPROPERTY(EditAnywhere, Category="RollPitchYawSettings")
	int32 RandomSeed = 123456;
};

USTRUCT()
struct FPVDistributionRollPitchYawSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="RollPitchYawSettings")
	TArray<FPVRollPitchYawSettings> RollPitchYaw;
};

USTRUCT()
struct FPVDistributionVectorParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Vector Settings")
	FPVDistributionAimVectorSettings AimVectorSettings;

	UPROPERTY(EditAnywhere, Category="Vector Settings")
	FPVDistributionFaceVectorSettings FaceVectorSettings;

	UPROPERTY(EditAnywhere, Category="Vector Settings")
	FPVDistributionRollPitchYawSettings RollPitchYawSettings;
};

UENUM()
enum class EPVDistributionSettingsMode : uint8
{
	ParametricSettings UMETA(DisplayName="Use Parametric Settings"),
	HormoneBasedSettings UMETA(DisplayName="Use Hormone Based Settings")
};

USTRUCT()
struct FPVHormoneDistributionSettings
{
	GENERATED_BODY()

	FPVHormoneDistributionSettings()
	{
		InstanceSpacingRamp.InitializeLinearCurve();
	}

	UPROPERTY(EditAnywhere, Category="Distribution Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip="Threshold controlling foliage release based on an ethylene-like signal.\n\nHigher Threshold → more buds/branches retained, making the plant denser and bushier.\nLower Threshold → fewer buds/branches retained, resulting in a sparser, pruned structure."))
	float EthyleneThreshold = 0.85f;

	UPROPERTY(EditAnywhere, Category="Distribution Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip="Minimum distance between placed instances.\n\nHigher spacing yields a more open distribution; lower spacing allows denser placement."))
	float InstanceSpacing = 0.3f;

	UPROPERTY(EditAnywhere, Category="Distribution Settings", meta=(PCG_Overridable, XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f, Tooltip="Ramp that varies instance spacing across the height of the plant\n\nUseful to reduce spacing in some areas based on the height of the plant."))
	FPVFloatRamp InstanceSpacingRamp;

	UPROPERTY(EditAnywhere, Category="Distribution Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip="Strength of the spacing ramp's influence.\n\nBlends the ramp with the base spacing. Lower values favor the base spacing (subtle effect); higher values apply the ramp more strongly and can amplify spacing differences."))
	float InstanceSpacingRampEffect = 0.0f;

	UPROPERTY(EditAnywhere, Category="Distribution Settings", meta=(PCG_Overridable, ClampMin=-1, ClampMax=1000, Tooltip="Caps the number of instances per branch\n\nlimit on how many foliage instances can be placed per branch to avoid overcrowding."))
	int32 MaxPerBranch = -1;
};

USTRUCT()
struct FPVHormoneScaleSettings
{
	GENERATED_BODY()

	FPVHormoneScaleSettings()
	{
		ScaleRamp.InitializeLinearCurve();
	}

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, UIMin=0.0f, UIMax=5.0f, Tooltip="Default size multiplier for placed foliage\n\nSets the base uniform scale applied to each instance before randomness and ramps are considered. Increase to enlarge all instances proportionally; decrease for smaller foliage. Final size still respects Min/Max limits."))
	float BaseScale = 1.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip="Impact of branch size on foliage size\n\nThe size of the foliage being scattered will be chosen in relation to the physical size of the branch it is distributed on. The largest branches will be distributed the largest foliage pieces."))
	float BranchScaleImpact = 0.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, UIMin=0.0f, UIMax=5.0f, Tooltip="Minimum allowed instance size.\n\nClamps the final computed scale so it never goes below this value. Use to prevent tiny, hard-to-see instances."))
	float MinScale = 0.5f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, UIMin=0.0f, UIMax=5.0f, Tooltip="Maximum allowed instance size.\n\nClamps the final computed scale so it never exceeds this value. Use to cap unusually large instances for visual consistency."))
	float MaxScale = 1.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, UIMin=0.0f, UIMax=5.0f, Tooltip="Lower bound for per-instance size variation.\n\nSets the minimum of the random scale range used to vary instance sizes. Each instance samples within Random Scale Min–Max, then combines with Base Scale and any ramps (respecting Min/Max Scale)."))
	float RandomScaleMin = 1.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=1.0f, UIMin=1.0f, UIMax=5.0f, Tooltip="Upper bound for per-instance size variation.\n\nSets the maximum of the random scale range used to vary instance sizes. Each instance samples within Random Scale Min–Max, then combines with Base Scale and any ramps (respecting Min/Max Scale)."))
	float RandomScaleMax = 1.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f, Tooltip="Curve that varies scale across the height of the plant\n\nUse to taper foliage toward tips or emphasize size in targeted regions."))
	FPVFloatRamp ScaleRamp;
};

USTRUCT()
struct FPVHormoneAngleSettings
{
	GENERATED_BODY()

	FPVHormoneAngleSettings()
	{
		AxilAngleRamp.InitializeLinearCurve();
	}

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, Tooltip="Use a custom axil angle instead of the default.\n\nEnables a user-defined orientation. When on, the system uses AxilAngle and the AxilAngleRamp settings (and Effect) to set the tilt of foliage relative to its parent branch direction, overriding any automatic/species defaults."))
	bool OverrideAxilAngle = true;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, EditCondition="OverrideAxilAngle", ClampMin = -90.0f, ClampMax=90.0f, UIMin=-90.0f, UIMax=90.0f, Tooltip="Base tilt from the parent axis\n\nSets the base axil angle in degrees—the tilt of the instance relative to the parent branch's direction. Acts as the lower bound when used with a ramp; higher values tilt foliage further away from the branch axis."))
	float AxilAngle = 35.0f;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(EditCondition="OverrideAxilAngle", XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=-1.0f, YAxisMax=1.0f, Tooltip="Ramp that varies the axil angle across the height of the plant\n\nIts output is remapped to an angle range defined by AxilAngle and AxilAngleRampUpperValue, modulated by AxilAngleRampEffect."))
	FPVFloatRamp AxilAngleRamp;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, EditCondition="OverrideAxilAngle", ClampMin=0.0f, ClampMax=90.0f, UIMin=0.0f, UIMax=90.0f, Tooltip="Max angle used when the ramp\n\nProvides detailed control over this parameter to balance visual quality and performance. Valid values: 0.0–90.0."))
	float AxilAngleRampUpperValue = 45.0f;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, EditCondition="OverrideAxilAngle", ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, Tooltip="Adjusts this parameter for finer control.\n\nDefines the upper axil angle reached when AxilAngleRamp evaluates to 1. Together with AxilAngle, it forms the min–max range for ramp-driven orientation."))
	float AxilAngleRampEffect = 0.0f;
};

USTRUCT()
struct FPVHormonePhyllotaxySettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, Tooltip="Reset phyllotaxy per branch.\n\nBranch orientation is used to align the initial phyllotaxy. This setting will reset it per branch so that its no longer tied to parent orientation."))
	bool ResetPhyllotaxy = false;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, Tooltip="Pattern for arranging buds/leaves around the stem.\n\nSelects the phyllotactic pattern used for placement (e.g., Alternate, Opposite, Whorled, Spiral). This defines the sequence and angular spacing of buds/leaves around the stem and along its length."))
	EPhyllotaxyType PhyllotaxyType = EPhyllotaxyType::Alternate;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, EditCondition="PhyllotaxyType == EPhyllotaxyType::Spiral", EditConditionHides))
	EPhyllotaxyFormation PhyllotaxyFormation = EPhyllotaxyFormation::Octastichous;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, EditCondition="PhyllotaxyType == EPhyllotaxyType::Whorled", EditConditionHides, ClampMin=1, ClampMax=10, UIMin=1, UIMax=10, Tooltip="Minimum buds/leaves per node.\n\nSets the lower bound on the number of buds/leaves generated at each node. Guarantees at least this many instances (subject to spacing and other constraints). Should be ≤ MaximumNodeBuds. Applied when Whorled phyllotaxy is selected."))
	int32 MinimumNodeBuds = 2;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, EditCondition="PhyllotaxyType == EPhyllotaxyType::Whorled", EditConditionHides, ClampMin=1, ClampMax=10, UIMin=1, UIMax=10, Tooltip="Maximum buds/leaves per node.\n\nCaps the number of buds/leaves spawned. Use with MinimumNodeBuds to bound density and keep arrangements predictable. Applied when Whorled phyllotaxy is selected."))
	int32 MaximumNodeBuds = 3;
	
	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, Tooltip="Switch between single and multiple buds at the tip of the branch. Multi bud option is not available for grafter right now"))
	bool bSingleBudTip = true;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=360.0f, UIMin=0.0f, UIMax=360.0f, Tooltip="Extra divergence angle (°) added to the phyllotaxy pattern\n\nAdds an angular offset to the base phyllotactic divergence."))
	float PhyllotaxyAdditionalAngle = 0.0f;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=360.0f, UIMin=0.0f, UIMax=360.0f, Tooltip="Initial offset value for the phyllotaxy (rotation around parent).\n\nValues are in degrees."))
	float PhyllotaxyOffset = 0.0f;
};

USTRUCT()
struct FPVDistributionHormoneBasedParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Distribution Settings", meta=(ShowOnlyInnerProperties))
	FPVHormoneDistributionSettings DistributionSettings;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(ShowOnlyInnerProperties))
	FPVHormoneScaleSettings ScaleSettings;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(ShowOnlyInnerProperties))
	FPVHormoneAngleSettings AngleSettings;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(ShowOnlyInnerProperties))
	FPVHormonePhyllotaxySettings PhyllotaxySettings;
};


UENUM()
enum class EPVDistributionBasis : uint8
{
	Plant UMETA(DisplayName="Plant"),
	Branch UMETA(DisplayName="Branch")
};

USTRUCT()
struct FPVParametricSpacingSettings
{
	GENERATED_BODY()

	FPVParametricSpacingSettings()
	{
		SpacingRamp.InitializeLinearCurve();
	}

	UPROPERTY(EditAnywhere, Category="Spacing Settings", meta=(PCG_Overridable, UIMin=0, UIMax=100, ClampMin=0, ClampMax=10000))
	int32 BranchDensity = 45;

	UPROPERTY(EditAnywhere, Category="Spacing Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f))
	float RelativeStart = 0.0f;

	UPROPERTY(EditAnywhere, Category="Spacing Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f))
	float RelativeEnd = 1.0f;

	UPROPERTY(EditAnywhere, Category="Spacing Settings", meta=(PCG_Overridable))
	bool LimitStartGeneration = false;

	UPROPERTY(EditAnywhere, Category="Spacing Settings",
		meta=(PCG_Overridable, ClampMin=0, ClampMax=10, EditCondition="LimitStartGeneration", EditConditionHides))
	int32 StartGeneration = 0;

	UPROPERTY(EditAnywhere, Category="Spacing Settings", meta=(PCG_Overridable))
	bool LimitEndGeneration = false;

	UPROPERTY(EditAnywhere, Category="Spacing Settings",
		meta=(PCG_Overridable, ClampMin=0, ClampMax=10, EditCondition="LimitEndGeneration", EditConditionHides))
	int32 EndGeneration = 0;

	UPROPERTY(EditAnywhere, Category="Spacing Settings", meta=(PCG_Overridable))
	EPVDistributionBasis SpacingBasis = EPVDistributionBasis::Plant;

	UPROPERTY(EditAnywhere, Category="Spacing Settings",
		meta=(PCG_Overridable, XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp SpacingRamp;
};

USTRUCT()
struct FPVParametricPhyllotaxySettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings",
		meta=(PCG_Overridable, Tooltip=
			"Reset phyllotaxy per branch.\n\nBranch orientation is used to align the initial phyllotaxy. This setting will reset it per branch so that its no longer tied to parent orientation."
		))
	bool ResetPhyllotaxy = false;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings",
		meta=(PCG_Overridable, Tooltip=
			"Pattern for arranging buds/leaves around the stem.\n\nSelects the phyllotactic pattern used for placement (e.g., Alternate, Opposite, Whorled, Spiral). This defines the sequence and angular spacing of buds/leaves around the stem and along its length."
		))
	EPhyllotaxyType PhyllotaxyType = EPhyllotaxyType::Spiral;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings",
		meta=(PCG_Overridable, EditCondition="PhyllotaxyType == EPhyllotaxyType::Spiral", EditConditionHides))
	EPhyllotaxyFormation PhyllotaxyFormation = EPhyllotaxyFormation::Octastichous;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings",
		meta=(PCG_Overridable, EditCondition="PhyllotaxyType == EPhyllotaxyType::Whorled", EditConditionHides, ClampMin=1, ClampMax=10, UIMin=1, UIMax=10, Tooltip=
			"Minimum buds/leaves per node.\n\nSets the lower bound on the number of buds/leaves generated at each node. Guarantees at least this many instances (subject to spacing and other constraints). Should be ≤ MaximumNodeBuds. Applied when Whorled phyllotaxy is selected."
		))
	int32 MinimumNodeBuds = 2;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings",
		meta=(PCG_Overridable, EditCondition="PhyllotaxyType == EPhyllotaxyType::Whorled", EditConditionHides, ClampMin=1, ClampMax=10, UIMin=1, UIMax=10, Tooltip=
			"Maximum buds/leaves per node.\n\nCaps the number of buds/leaves spawned. Use with MinimumNodeBuds to bound density and keep arrangements predictable. Applied when Whorled phyllotaxy is selected."
		))
	int32 MaximumNodeBuds = 3;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(PCG_Overridable, Tooltip="Switch between single and multiple buds at the tip of the branch"))
	bool bSingleBudTip = true;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings",
		meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=360.0f, UIMin=0.0f, UIMax=360.0f, Tooltip=
			"Extra divergence angle (°) added to the phyllotaxy pattern\n\nAdds an angular offset to the base phyllotactic divergence."))
	float PhyllotaxyAdditionalAngle = 0.0f;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings",
		meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=360.0f, UIMin=0.0f, UIMax=360.0f, Tooltip=
			"Initial offset value for the phyllotaxy (rotation around parent).\n\nValues are in degrees."))
	float PhyllotaxyOffset = 0.0f;
};

USTRUCT()
struct FPVParametricAngleSettings
{
	GENERATED_BODY()

	FPVParametricAngleSettings()
	{
		AxilAngleRamp.InitializeLinearCurve();
	}

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=360.0f))
	float Rotation = 0.0f;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, ClampMin=-90.0f, ClampMax=90.0f, UIMin = -90.0f, UIMax = 90.0f))
	float AxilAngle = 35.0f;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, ClampMin=-45.0f, ClampMax=0.0f))
	float RandomizeAxilAngleMinimum = 0.0f;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=45.0f))
	float RandomizeAxilAngleMaximum = 0.0f;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(PCG_Overridable))
	EPVDistributionBasis AxilAngleRampBasis = EPVDistributionBasis::Plant;

	UPROPERTY(EditAnywhere, Category="Angle Settings",
		meta=(PCG_Overridable, XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=-1.0f, YAxisMax=1.0f))
	FPVFloatRamp AxilAngleRamp;
};

USTRUCT()
struct FPVParametricScaleSettings
{
	GENERATED_BODY()

	FPVParametricScaleSettings()
	{
		ScaleRamp.InitializeLinearCurve(FVector2f(0.f, 1.f), FVector2f(1.f, 0.1f));
	}

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable))
	EPVDistributionBasis ScaleRampBasis = EPVDistributionBasis::Plant;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=10.0f))
	float BaseScale = 1.0f;
	
	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, EditCondition="ScaleRampBasis == EPVDistributionBasis::Branch", EditConditionHides, Tooltip="Impact of branch size on foliage size\n\nThe size of the foliage being scattered will be chosen in relation to the physical size of the branch it is distributed on. The largest branches will be distributed the largest foliage pieces."))
	float BranchScaleImpact = 0.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=0.0f, ClampMax=1.0f))
	float RandomizeScaleMinimum = 1.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(PCG_Overridable, ClampMin=1.0f, ClampMax=2.0f))
	float RandomizeScaleMaximum = 1.0f;

	UPROPERTY(EditAnywhere, Category="Scale Settings",
		meta=(PCG_Overridable, XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp ScaleRamp;
};

USTRUCT()
struct FPVDistributionParametricParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Spacing Settings", meta=(ShowOnlyInnerProperties))
	FPVParametricSpacingSettings SpacingSettings;

	UPROPERTY(EditAnywhere, Category="Phyllotaxy Settings", meta=(ShowOnlyInnerProperties))
	FPVParametricPhyllotaxySettings PhyllotaxySettings;

	UPROPERTY(EditAnywhere, Category="Angle Settings", meta=(ShowOnlyInnerProperties))
	FPVParametricAngleSettings AngleSettings;

	UPROPERTY(EditAnywhere, Category="Scale Settings", meta=(ShowOnlyInnerProperties))
	FPVParametricScaleSettings ScaleSettings;
};
