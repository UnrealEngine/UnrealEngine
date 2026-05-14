// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Utils/PVFloatRamp.h"
#include "Nodes/PVObjectInteractionSettings.h"
#include "PVGrowerParams.generated.h"
class UStaticMesh;

USTRUCT()
struct FPVAuxinParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Advanced Auxin Controls", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float AuxinFalloff = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Advanced Auxin Controls", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float ApicalDominance = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Advanced Auxin Controls", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float RadicalAuxin = 0.0f;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use FPVGrowerGravityParams::MinGravitationalDot instead."))
	float MinGravitationalDot = 0.0f;
};

UENUM()
enum class EPVHitGroundBehaviour : uint8
{
	Kill,
	Deflect,
	Ignore,
};

USTRUCT()
struct FPVGrowerGravityParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Basic", meta=(UIMin=0.0f, UIMax=10.0f))
	float GravitationalForce = 9.8f;

	UPROPERTY(EditAnywhere , Category = "Basic" , meta=(UIMin=0.0f, UIMax=2.0f, ClampMin=0.0f))
	float CellWeight = 0.05f;

	UPROPERTY(EditAnywhere , Category = "Basic", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f))
	float FoliageWeight = 0.05f;

	UPROPERTY(EditAnywhere , Category = "Basic", meta=(DisplayName = "Branch Break Tension Threshold", UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float BranchWeightBreakThreshold = 0.33f;

	UPROPERTY(EditAnywhere , Category = "Basic")
	EPVHitGroundBehaviour HitGroundBehaviour = EPVHitGroundBehaviour::Kill;

	UPROPERTY(EditAnywhere , Category = "Basic", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float MinGravitationalDot = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Reinforcement", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float TrunkReinforcement = 0.5f;

	UPROPERTY(EditAnywhere , Category = "Reinforcement", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float InputReinforcement = 0.5f;
	
	UPROPERTY()
	bool bCustom =	true;

	UPROPERTY(EditAnywhere , Category = "Cell Density")
	FFloatRange CellDensity = FFloatRange(7000, 10000);

	UPROPERTY(EditAnywhere , Category = "Cell Density", meta=(UIMin=1.0f, UIMax=100.0f, ClampMin=1.0f))
	float CellDevelopmentTime = 5.0f;
};

USTRUCT()
struct FPVFoliageParams
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Basic Settings" , meta=(UIMin=0.001f, UIMax=5.0f, ClampMin=0.001f))
	float StartScale = 0.2f;

	UPROPERTY(EditAnywhere, Category = "Basic Settings" , meta=(UIMin=0.001f, UIMax=5.0f, ClampMin=0.001f))
	float EndScale = 0.8f;

	UPROPERTY(EditAnywhere, Category = "Basic Settings", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f, ToolTip="Fraction of growth cycles until the tree reaches full leaf scale. 0 = instant full scale, 1 = full scale after 100 cycles."))
	float DevelopmentTime = 0.1f;

	UPROPERTY(EditAnywhere, Category = "Basic Settings" , meta=(UIMin=0, UIMax=5, ClampMin=0, ClampMax=10))
	int Density = 3;

	UPROPERTY(EditAnywhere, Category = "Hormone Control", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float EthyleneBuildup = 0.15f;

	UPROPERTY(EditAnywhere, Category = "Hormone Control" , meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float EthyleneThreshold = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Hormone Control" , meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float AbscisicAcid = 0;

	UPROPERTY(EditAnywhere, Category = "Hormone Control" , meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float AuxinRetention = 0.0;
};

static int PhyllotaxyTypeAngles[] = {180,0,90,90,0};

UENUM()
enum class EPVGrowthPhyllotaxyType : uint8
{
	Alternate,
	Opposite,
	Decussate,
	Whorled,
	Spiral,
};

UENUM()
enum class EPVGrowthPhyllotaxyFormation : uint8
{
	Disticious = 180,
	Tristicious = 120,
	Pentasticious = 144,
	Octasticious = 135,
	Parasticious = 0,
};

USTRUCT()
struct FPVGrowerSettingsTargetInfo
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Target")
	bool bTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Target")
	bool bBranch = true;

	FString ToString() const
	{
		auto AddTargetInString = ([](FString& Targets, const FString& CurrentTarget)
			{
				if (CurrentTarget.IsEmpty())
					return;

				if (!Targets.IsEmpty())
				{
					Targets += ", ";
				}

				Targets += CurrentTarget;
			});

		FString Targets;

		if (bTrunk)
		{
			AddTargetInString(Targets, TEXT("Trunk"));
		}
		if (bBranch)
		{
			AddTargetInString(Targets, TEXT("Branch"));
		}

		if (Targets.IsEmpty())
		{
			Targets = TEXT("None");
		}

		return FString::Printf(TEXT("Target(s): %s"), *Targets);
	}
};

USTRUCT()
struct FPVGrowerPhyllotaxyTargetInfo : public FPVGrowerSettingsTargetInfo
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Target", meta = (DisplayAfter = "bBranch"))
	bool bFoliage = false;

	FString ToString() const
	{
		auto AddTargetInString = ([](FString& TargetsStr, const FString& CurrentTarget)
		{
			if (CurrentTarget.IsEmpty()) return;
			if (!TargetsStr.IsEmpty()) TargetsStr += ", ";
			TargetsStr += CurrentTarget;
		});

		FString TargetsStr;
		if (bTrunk)   AddTargetInString(TargetsStr, TEXT("Trunk"));
		if (bBranch)  AddTargetInString(TargetsStr, TEXT("Branch"));
		if (bFoliage) AddTargetInString(TargetsStr, TEXT("Foliage"));
		if (TargetsStr.IsEmpty()) TargetsStr = TEXT("None");
		return FString::Printf(TEXT("Target(s): %s"), *TargetsStr);
	}
};

USTRUCT()
struct FPVGrowerPhyllotaxyParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Axial Angle", meta=(UIMin=0.0f, UIMax=90.0f, ClampMin=-90.0f, ClampMax=90.0f))
	float AxilAngle = 35.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy")
	EPVGrowthPhyllotaxyType Type = EPVGrowthPhyllotaxyType::Spiral;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "Type == EPVGrowthPhyllotaxyType::Spiral", EditConditionHides))
	EPVGrowthPhyllotaxyFormation Formation = EPVGrowthPhyllotaxyFormation::Octasticious;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy" , meta = (EditCondition = "Type == EPVGrowthPhyllotaxyType::Whorled", EditConditionHides))
	uint32 Min = 3;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "Type == EPVGrowthPhyllotaxyType::Whorled", EditConditionHides))
	uint32 Max = 6;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta=(UIMin=0.0f, UIMax=360.0f))
	float AdditionalAngle = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta=(UIMin=0.0f, UIMax=360.0f))
	float Offset = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Behavior", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float Flatten = 0.0f;

	UPROPERTY()
	int32 ShowStagger = 1;

	UPROPERTY(EditAnywhere , Category = "Behavior", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f, EditCondition="ShowStagger > 0", EditConditionHides))
	float Stagger = 0.0f;

	UPROPERTY()
	int32 ShowReset = 1;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta=(EditCondition="ShowReset > 0", EditConditionHides))
	bool bReset = false;
};

USTRUCT()
struct FPVGrowerBifurcationParams
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Basic")
	bool bEnableBifurcation = false;

	UPROPERTY(EditAnywhere , Category = "Basic", meta = (EditCondition = "bEnableBifurcation == true", UIMin=0.0f, UIMax=90.0f, ClampMin=-90.0f, ClampMax=90.0f))
	float SplitAngle = 60.0f;

	UPROPERTY(EditAnywhere , Category = "Basic", meta = (EditCondition = "bEnableBifurcation == true", UIMin=-0.5f, UIMax=0.5f, ClampMin=-0.5f, ClampMax=0.5f))
	float SplitBias = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Basic", meta = (EditCondition = "bEnableBifurcation == true", UIMin=2, UIMax=10, ClampMin=2))
	uint32 SplitMin = 2;

	UPROPERTY(EditAnywhere , Category = "Basic", meta = (EditCondition = "bEnableBifurcation == true", UIMin=2, UIMax=10, ClampMin=2))
	uint32 SplitMax = 2;

	UPROPERTY(EditAnywhere , Category = "Hormone Controls", meta = (EditCondition = "bEnableBifurcation == true", UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float SplitThreshold = 0.33f;

	UPROPERTY(EditAnywhere , Category = "Hormone Controls", meta = (EditCondition = "bEnableBifurcation == true", UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float CytokininBuildup = 0.33f;

	UPROPERTY(EditAnywhere , Category = "Hormone Controls", meta = (EditCondition = "bEnableBifurcation == true", UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float CytokininRandomness = 0.33f;
};

USTRUCT()
struct FPVPhototropismParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Phototropic Settings", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float Apical = 0.25;

	UPROPERTY(EditAnywhere , Category = "Phototropic Settings", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float ApicalBias = 0.1f;

	UPROPERTY(EditAnywhere , Category = "Phototropic Settings", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float Axillary = 0.1f;

	UPROPERTY(EditAnywhere , Category = "Phototropic Settings", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float AxillaryBias = 0.75f;

	UPROPERTY(EditAnywhere , Category = "Photosynthetic Impact", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float LightRequirement = 0.0f;
};

USTRUCT()
struct FPVDirectionalParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Random", meta=(UIMin=0.0f, UIMax=45.0f))
	float ApicalRandomAngle = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Random", meta=(UIMin=0.0f, UIMax=45.0f))
	float AxillaryRandomAngle = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Random", meta=(UIMin=0.0f, UIMax=45.0f))
	float CodominentRandomAngle = 0.0f;
};

UENUM()
enum class EPVRampBasis : uint8 { PlantTargetLength, BranchTargetLength };

USTRUCT()
struct FPVTrunkGrowthParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Basic Global", meta=(UIMin=1, ClampMin=1))
	uint8 MaxGeneration = 25;

	UPROPERTY(EditAnywhere , Category = "Basic Global", meta=(UIMin=0.0005f, UIMax=0.01f, ClampMin=0.0001f))
	float IncrementalRadius = 0.0033f;

	UPROPERTY(EditAnywhere , Category = "Basic Global", meta=(UIMin=0.2f, UIMax=15.0f, ClampMin=0.001f))
	float PlantTargetLength = 5.0f;

	UPROPERTY(EditAnywhere , Category = "Basic Global")
	float BranchTargetLength = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Internode Length" , meta=(UIMin=0.0f, UIMax=1.0f))
	float SegmentLength = 0.25;
	
	UPROPERTY(EditAnywhere , Category = "Internode Length" , meta=(UIMin=0.1f, UIMax=2.0f, ClampMin=0.001f))
    float BranchScale = 1.0f;

	UPROPERTY(EditAnywhere , Category = "Internode Length", meta=(UIMin=-1.0f, UIMax=1.0f, ClampMin=-1.0f, ClampMax=1.0f))
	float LengthLightImpact = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Internode Length", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float LightRandomness = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Internode Length", meta=(UIMin=0.0f, UIMax=1.0f))
	float LengthBias = 0.0f;

	UPROPERTY(/*meta=(UIMin=0.0f, UIMax=1.0f)*/)
	float AuxinImpact = 0.0f;

	UPROPERTY()
	float LengthSeedScaleImpact = 1.0f;

	UPROPERTY(EditAnywhere , Category = "Axillary Resources", meta=(UIMin=0.0f, UIMax=2.0f, ClampMin=0.0f))
	float AxillaryParentGrowth = 1.0f;

	UPROPERTY(EditAnywhere , Category = "Axillary Resources", meta=(UIMin=0.0f, UIMax=2.0f, ClampMin=0.0f))
	float AxillaryChildGrowth = 1.0f;

	UPROPERTY(EditAnywhere , Category = "Axillary Resources")
	bool bAxillaryRetry = true;

	UPROPERTY(EditAnywhere , Category = "Axillary Resources")
	bool bAxillaryUseChildGradient = false;

	UPROPERTY(EditAnywhere , Category = "Axillary Resources" , DisplayName = "Ramp Basis")
	EPVRampBasis AxillaryRampBasis = EPVRampBasis::PlantTargetLength;

	UPROPERTY(EditAnywhere, Category= "Axillary Resources", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp AxillaryPriorityGradient;

	UPROPERTY(EditAnywhere , Category = "Axillary Resources" , DisplayName = "Child Ramp Basis", meta=(EditCondition = "bAxillaryUseChildGradient == true", EditConditionHides))
	EPVRampBasis AxillaryChildRampBasis = EPVRampBasis::PlantTargetLength;

	UPROPERTY(EditAnywhere, Category= "Axillary Resources", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f, EditCondition = "bAxillaryUseChildGradient == true", EditConditionHides))
	FPVFloatRamp AxillaryPriorityChildGradient;

	UPROPERTY(EditAnywhere , Category = "Apical Resources", meta=(UIMin=0.0f, UIMax=2.0f, ClampMin=0.0f))
	float ApicalParentGrowth = 1.0f;

	UPROPERTY(EditAnywhere , Category = "Apical Resources", meta=(UIMin=0.0f, UIMax=2.0f, ClampMin=0.0f))
	float ApicalChildGrowth = 1.0f;
	
	UPROPERTY(EditAnywhere , Category = "Apical Resources" , DisplayName = "Ramp Basis")
	EPVRampBasis ApicalRampBasis = EPVRampBasis::PlantTargetLength;

	UPROPERTY(EditAnywhere, Category= "Apical Resources", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp ApicalPriorityGradient;

	UPROPERTY(EditAnywhere , Category = "Apical Resources")
	bool bApicalUseChildGradient = false;

	UPROPERTY(EditAnywhere , Category = "Apical Resources" , DisplayName = "Child Ramp Basis", meta=(EditCondition = "bApicalUseChildGradient == true", EditConditionHides))
	EPVRampBasis ApicalChildRampBasis = EPVRampBasis::PlantTargetLength;

	UPROPERTY(EditAnywhere, Category= "Apical Resources", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f, EditCondition = "bApicalUseChildGradient == true", EditConditionHides))
	FPVFloatRamp ApicalPriorityChildGradient;

	UPROPERTY(EditAnywhere , Category = "Advanced Globals", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float SeedScaleEffect = 1.0f;

	UPROPERTY(EditAnywhere , Category = "Advanced Globals", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float WhorledRadiusImpact = 0.5f;

	UPROPERTY(EditAnywhere , Category = "Advanced Globals", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float Corymb = 0.0f;

	FPVTrunkGrowthParams()
	{
		ApicalPriorityGradient.InitializeLinearCurve(FVector2f(0.f, 1.f), FVector2f(1.f, 0.f));
		ApicalPriorityChildGradient.InitializeLinearCurve(FVector2f(0.f, 1.f), FVector2f(1.f, 0.f));
		AxillaryPriorityGradient.InitializeLinearCurve();
		AxillaryPriorityChildGradient.InitializeLinearCurve();
	}
};

USTRUCT()
struct FPVGuideParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "GuideSettings")
	float GuidFollowStrength = 0.0;

	UPROPERTY(EditAnywhere , Category = "GuideSettings")
	float GuideSearchDistance = 0.0;

	UPROPERTY(EditAnywhere , Category = "GuideSettings")
	float GuideGravityOverride = 0.0;

	UPROPERTY(EditAnywhere , Category = "GuideSettings")
	bool bUse = false;
};

UENUM()
enum class EPVAbscissionMode : uint8
{
	Kill,
	Degrade
};

USTRUCT()
struct FPVAgeSenescenceParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Gravity Senescence/Abscision" ,  meta=(ToolTip = "Reset the age for resume growth, When reset is false the age of incoming skeleton is resumed."))
	bool bResetOnResumeGrowth = true;
	
	UPROPERTY(EditAnywhere , Category = "Gravity Senescence/Abscision")
	EPVAbscissionMode Mode = EPVAbscissionMode::Degrade;

	UPROPERTY(EditAnywhere , Category = "Gravity Senescence/Abscision" , meta=(UIMin=1, UIMax=50))
	int SenescenceAge = 20;

	UPROPERTY(EditAnywhere , Category = "Gravity Senescence/Abscision" , meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, EditCondition = "Mode == EPVAbscissionMode::Degrade"))
	float DegradationAmount = 0;

	UPROPERTY(EditAnywhere , Category = "Gravity Senescence/Abscision" , meta=(UIMin=0, EditCondition = "Mode == EPVAbscissionMode::Kill"))
	int SenescenceMin = 1;

	UPROPERTY(EditAnywhere , Category = "Gravity Senescence/Abscision" , meta=(UIMin=0, EditCondition = "Mode == EPVAbscissionMode::Kill"))
	int SenescenceMax = 5;

	UPROPERTY(EditAnywhere , Category = "Gravity Senescence/Abscision" , meta=(UIMin=0.0f, UIMax=1.0f))
	float RetentionRadius = 0;
};

USTRUCT()
struct FPVLightSenescenceParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Light Senescence/Abscission", meta=(UIMin=0.0f, UIMax=1.0f, ClampMin=0.0f, ClampMax=1.0f))
	float SenescenceThreshold = 0.33f;

	UPROPERTY(EditAnywhere , Category = "Light Senescence/Abscission" , meta=(UIMin=0))
	int SenescenceMin = 1;

	UPROPERTY(EditAnywhere , Category = "Light Senescence/Abscission" , meta=(UIMin=0))
	int SenescenceMax = 5;
	
	UPROPERTY(EditAnywhere , Category = "Light Senescence/Abscission" , meta=(UIMin=0.0f, UIMax=1.0f))
	float RetentionRadius = 0;
};

USTRUCT()
struct FPVGrowerAuxinWithTargets
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerSettingsTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "Branching", meta = (ShowOnlyInnerProperties))
	FPVAuxinParams Params;
};

USTRUCT()
struct FPVGrowerPhototropismWithTargets
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerSettingsTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta = (ShowOnlyInnerProperties))
	FPVPhototropismParams Params;
};

USTRUCT()
struct FPVGrowerDirectionalWithTargets
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerSettingsTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta = (ShowOnlyInnerProperties))
	FPVDirectionalParams Params;
};

USTRUCT()
struct FPVGrowerPhyllotaxyWithTargets
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerPhyllotaxyTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (ShowOnlyInnerProperties))
	FPVGrowerPhyllotaxyParams Params;
};

USTRUCT()
struct FPVGrowerBifurcationWithTargets
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerSettingsTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "Bifurcation", meta = (ShowOnlyInnerProperties))
	FPVGrowerBifurcationParams Params;
};

UENUM()
enum class EPVPresetTarget : uint8
{
	Trunk,
	Branch
};

/**
 * Pre-calculated geometry for a single leaf mesh.
 * Built once when LeafMesh is selected in the editor; vertices/indices are
 * reused every growth cycle without re-extracting from the render data.
 */
struct FPVLeafMeshGeometry
{
	TArray<FVector3f> Vertices;  // object-space vertex positions (cm)
	TArray<uint32>    Indices;   // triangle index buffer
	FVector3f         ObjMin = FVector3f(0.f);  // object-space AABB min
	FVector3f         ObjMax = FVector3f(0.f);  // object-space AABB max

	bool IsValid() const { return Vertices.Num() > 0 && Indices.Num() > 0; }
	void Reset()         { Vertices.Empty(); Indices.Empty(); ObjMin = ObjMax = FVector3f(0.f); }
};

/** A single leaf placement: world-space transform and the branch it belongs to. */
struct FPVLeafTransform
{
	FTransform Transform;
	int32      BranchNumber = 0;
};

USTRUCT()
struct FPVGrowerParams
{
	GENERATED_BODY()

	FPVGrowerParams()
	{
		Phyllotaxy.ShowReset = 0;
		LeafPhyllotaxy.ShowStagger = 0;
	}

public:
	UPROPERTY(EditAnywhere , Category = "Basic" , meta=(UIMin=1.0f, UIMax=45.0f, PCG_Overridable))
	uint32 GrowthCycles = 1;

	UPROPERTY(EditAnywhere , Category = "Basic", meta =(PCG_NotOverridable))
	uint32 RandomSeed = 7023;
	
	UPROPERTY(EditAnywhere , Category = "Phyllotaxy | Trunk", meta =(PCG_NotOverridable))
	FPVGrowerPhyllotaxyParams Phyllotaxy;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta =(PCG_NotOverridable))
	bool bBranchPhyllotaxySameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy | Branch" , meta = (EditCondition = "bBranchPhyllotaxySameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVGrowerPhyllotaxyParams BranchPhyllotaxy;
	
	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta =(PCG_NotOverridable))
	bool bLeafPhyllotaxySameAsBranch = true;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy | Leaf" , meta = (EditCondition = "bLeafPhyllotaxySameAsBranch == false" , EditConditionHides, PCG_NotOverridable))
	FPVGrowerPhyllotaxyParams LeafPhyllotaxy;

	UPROPERTY(EditAnywhere , Category = "Growth", meta =(PCG_NotOverridable))
	FPVTrunkGrowthParams TrunkGrowth;

	UPROPERTY(EditAnywhere , Category = "Phototropism | Trunk", meta =(PCG_NotOverridable))
	FPVPhototropismParams Phototropism;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta =(PCG_NotOverridable))
	bool bBranchPhototropismSameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Phototropism | Branch" , meta = (EditCondition = "bBranchPhototropismSameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVPhototropismParams BranchPhototropism;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta =(PCG_NotOverridable, EditCondition = bSenescence))
	FPVLightSenescenceParams LightSenescence;

	UPROPERTY(EditAnywhere , Category = "Gravity", meta =(PCG_NotOverridable))
	FPVGrowerGravityParams GravityParams;

	UPROPERTY(EditAnywhere, Category = "Gravity", meta =(PCG_NotOverridable))
	bool bSenescence = true;

	UPROPERTY(EditAnywhere , Category = "Gravity", meta =(PCG_NotOverridable, EditCondition = bSenescence))
	FPVAgeSenescenceParams AgeSenescence;

	UPROPERTY(EditAnywhere , Category = "Bifurcation | Trunk", meta =(PCG_NotOverridable))
	FPVGrowerBifurcationParams Bifurcation;

	UPROPERTY(EditAnywhere , Category = "Bifurcation | Branch" , meta = (PCG_NotOverridable))
	FPVGrowerBifurcationParams BranchBifurcation;

	UPROPERTY(EditAnywhere , Category = "Directional | Trunk", meta =(PCG_NotOverridable))
	FPVDirectionalParams Directional;

	UPROPERTY(EditAnywhere , Category = "Directional", meta =(PCG_NotOverridable))
	bool bBranchDirectionalSameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Directional | Branch", meta = (EditCondition = "bBranchDirectionalSameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVDirectionalParams BranchDirectional;

	UPROPERTY(EditAnywhere , Category = "Auxin | Trunk", meta =(PCG_NotOverridable))
	FPVAuxinParams Auxin;

	UPROPERTY(EditAnywhere , Category = "Auxin", meta =(PCG_NotOverridable))
	bool bBranchAuxinConditionSameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Auxin | Branch" , meta = (EditCondition = "bBranchAuxinConditionSameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVAuxinParams BranchAuxin;

	UPROPERTY(EditAnywhere, Category = "Foliage", meta =(PCG_NotOverridable))
	FPVFoliageParams Foliage;

	UPROPERTY()
	FPVGuideParams GuideSettings;

	UPROPERTY(EditAnywhere , Category = "Object Interaction", meta =(PCG_NotOverridable))
	TArray<FPVColliderParams> ColliderSettings;

	/** Leaf mesh used as a light occluder during each growth cycle.
	 *  Geometry is pre-calculated when this is set; only per-leaf instance
	 *  transforms are computed at runtime. */
	UPROPERTY(EditAnywhere, Category = "Foliage", meta=(PCG_NotOverridable))
	TObjectPtr<UStaticMesh> FoliageMesh;

	/** Pre-calculated vertex/index data for LeafMesh.
	 *  Populated by PostEditChangeProperty or lazily on first growth cycle. */
	FPVLeafMeshGeometry CachedLeafMeshGeometry;

	void GetPhyllotaxy(FPVGrowerPhyllotaxyParams& OutPhyllotaxy, int Generation) const;

	float GetPhyllotaxyAngle(const FPVGrowerPhyllotaxyParams& InPhyllotaxy) const;

	void GetAuxin(FPVAuxinParams& OutAuxin, int Generation) const;

	void GetPhototropism(FPVPhototropismParams& OutPhototropism, int Generation) const;

	void GetDirectionalParams(FPVDirectionalParams& OutDirectional, int Generation) const;
	
	void GetBifurcation(FPVGrowerBifurcationParams& OutBifurcation, int Generation) const;
};