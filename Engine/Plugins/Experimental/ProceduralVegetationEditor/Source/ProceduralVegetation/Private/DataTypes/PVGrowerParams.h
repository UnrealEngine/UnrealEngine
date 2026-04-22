// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Utils/PVFloatRamp.h"
#include "PVGrowerParams.generated.h"

struct FPVColliderParams;
class UStaticMesh;

USTRUCT()
struct FPVBranchingParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Branching")
	float AuxinFalloff = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Branching")
	float ApicalDominance = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Branching")
	float CytokininBuildup = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Branching")
	float CytokininDominance = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Branching")
	float CytokininRandomness = 1.0f;

	UPROPERTY(EditAnywhere , Category = "Branching")
	float LightRequirement = 0.0f;
	
	UPROPERTY(EditAnywhere , Category = "Branching")
	float RadicalAuxin = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Branching")
	float MinGravitationalDot = 0.0f;
};

USTRUCT()
struct FPVAxialParams
{
	GENERATED_BODY()

		UPROPERTY(EditAnywhere , Category = "AxialElongation" , meta=(UIMin=0.0f, UIMax=1.0f))
	float Elongation = 0.25;

	UPROPERTY(EditAnywhere , Category = "AxialElongation" , meta=(UIMin=0.1f, UIMax=2.0f))
	float ChildScale = 1.0f;

	UPROPERTY(EditAnywhere , Category = "AxialElongation" , meta=(UIMin=0.0f, UIMax=1.0f))
	float SeedScaleEffect = 1.0f;

	UPROPERTY()
	float GibberellicAcid = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Gibberellic Acid Controls" , meta=(UIMin=0.0f, UIMax=1.0f))
	float Random = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Gibberellic Acid Controls", meta=(UIMin=-1.0f, UIMax=1.0f))
	float LightEffect = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Gibberellic Acid Controls", meta=(UIMin=0.0f, UIMax=1.0f))
	float AuxinEffect = 0.0f;
};

USTRUCT()
struct FPVLateralParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "LateralElongation", meta=(UIMin=0.0f, UIMax=0.01f))
	float Elongation = 0.0033f;

	UPROPERTY(EditAnywhere , Category = "LateralElongation", meta=(UIMin=0.0f, UIMax=1.0f))
	float SeedScaleEffect = 1.0f;
	
	UPROPERTY(EditAnywhere , Category = "LateralElongation", meta=(UIMin=0.0f, UIMax=1.0f))
	float WhorledImpact = 0.5f;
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

	UPROPERTY()
	bool bCustom =	true;

	UPROPERTY(EditAnywhere , Category = "Gravity")
	FFloatRange CellDensity = FFloatRange(7000, 10000);

	UPROPERTY(EditAnywhere , Category = "Gravity", meta=(UIMin=0.0f, UIMax=100.0f))
	float CellDevelopmentTime = 5.0f;

	UPROPERTY(EditAnywhere , Category = "Gravity", DisplayName = "Core Reinforcement", meta=(UIMin=0.0f, UIMax=1.0f))
	float CellDensityCore = 0.5f;

	UPROPERTY(EditAnywhere , Category = "Gravity", DisplayName = "Input Reinforcement", meta=(UIMin=0.0f, UIMax=1.0f))
	float CellDensityInput = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Gravity" , meta=(UIMin=0.0f, UIMax=10.0f))
	float CellWeight = 0.5f;

	UPROPERTY(EditAnywhere , Category = "Gravity", meta=(UIMin=0.0f, UIMax=1.0f))
	float LeafWeight = 0.1f;

	UPROPERTY(EditAnywhere , Category = "Gravity", meta=(UIMin=0.0f, UIMax=10.0f))
	float GravitationalForce = 9.8f;

	UPROPERTY(EditAnywhere , Category = "Gravity", meta=(UIMin=0.0f, UIMax=1.0f))
	float BranchWeightBreakThreshold = 0.33f;

	UPROPERTY(EditAnywhere , Category = "Gravity", meta=(UIMin=0.0f, UIMax=10.0f))
	EPVHitGroundBehaviour HitGroundBehaviour = EPVHitGroundBehaviour::Kill;
};

USTRUCT()
struct FPVLeafGrowthParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Leaf Growth")
	float Ethylene = 0.15f;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth" , meta=(UIMin=0.1f, UIMax=5.0f))
	float StartScale = 0.1f;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth" , meta=(UIMin=0.1f, UIMax=5.0f))
	float EndScale = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth" , meta=(UIMin=0, UIMax=10))
	int Density = 3;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth" , meta=(UIMin=0.0f, UIMax=1.0f))
	float AbscisicAcid = 0;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth" , meta=(UIMin=0.0f, UIMax=1.0f))
	float EthyleneThreshold = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth" , meta=(UIMin=0.0f, UIMax=1.0f))
	float LeafAuxinRetention = 0.0;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth", meta=(UIMin=0.0f, UIMax=1.0f, ToolTip="Fraction of growth cycles until the tree reaches full leaf scale. 0 = instant full scale, 1 = full scale after 100 cycles."))
	float SaplingTime = 0.1f;
};

USTRUCT()
struct FPVAbscissionScenesenseParams
{
	GENERATED_BODY()
	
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

	// UPROPERTY(EditAnywhere , Category = "Target")
	// bool bFoliage = false;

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

		// if (bFoliage)
		// {
		// 	AddTargetInString(Targets, TEXT("Foliage"));
		// }

		if (Targets.IsEmpty())
		{
			Targets = TEXT("None");
		}
		
		return FString::Printf(TEXT("Target(s): %s"), *Targets);
	}
};

USTRUCT()
struct FPVGrowerPhyllotaxyParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy")
	EPVGrowthPhyllotaxyType Type = EPVGrowthPhyllotaxyType::Spiral;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "Type == EPVGrowthPhyllotaxyType::Spiral", EditConditionHides))
	EPVGrowthPhyllotaxyFormation Formation = EPVGrowthPhyllotaxyFormation::Octasticious;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy" , meta = (EditCondition = "Type == EPVGrowthPhyllotaxyType::Whorled", EditConditionHides))
	uint32 Min = 3;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "Type == EPVGrowthPhyllotaxyType::Whorled", EditConditionHides))
	uint32 Max = 6;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy")
	float AdditionalAngle = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy")
	float Offset = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float Flatten = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy")
	float AxilAngle = 35.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy")
	bool bAllowCodominantBranching = false;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "bAllowCodominantBranching == true", EditConditionHides))
	float CodominantAxilAngle = 60.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "bAllowCodominantBranching == true", EditConditionHides))
	float CodominantAxilBias = 0.0f;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "bAllowCodominantBranching == true", EditConditionHides))
	uint32 CodominantBudMin = 2;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (EditCondition = "bAllowCodominantBranching == true", EditConditionHides))
	uint32 CodominantBudMax = 2;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy")
	bool bReset = false;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta=(UIMin=0.0f, UIMax=1.0f))
	float Stagger = 0.0f;
};

USTRUCT()
struct FPVPhototropismParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta=(UIMin=0.0f, UIMax=1.0f))
	float Apical = 0.25;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta=(UIMin=0.0f, UIMax=1.0f))
	float ApicalBias = 0.1f;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta=(UIMin=0.0f, UIMax=1.0f))
	float Axillary = 0.1f;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta=(UIMin=0.0f, UIMax=1.0f))
	float AxillaryBias = 0.75f;
};

USTRUCT()
struct FPVRandomAngleParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta=(UIMin=0.0f, UIMax=45.0f))
	float Apical = 0.0f;

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta=(UIMin=0.0f, UIMax=45.0f))
	float Axillary = 0.0f;

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta=(UIMin=0.0f, UIMax=45.0f))
	float Codominent = 0.0f;
};

USTRUCT()
struct FPVTrunkGrowthParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	float PlantLength = 5.0f;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	float ApicalParentGrowth = 1.0f;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	float ApicalChildGrowth = 1.0f;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	float AxillaryParentGrowth = 1.0f;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	float AxillaryChildGrowth = 1.0f;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	bool bAxillaryRetry = true;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	uint8 MaxGeneration = 25;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	float BranchLength = 0.0f;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	float Corymb = 0.0f;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	bool bAxillaryUseChildGradient = false;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	bool bAxillaryUseLFT = false;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	bool bApicalUseChildGradient = false;

	UPROPERTY(EditAnywhere , Category = "TrunkGrowth")
	bool bApicalUseLFT = false;

	UPROPERTY(EditAnywhere, Category="TrunkGrowth", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp ApicalPriorityGradient;

	UPROPERTY(EditAnywhere, Category="TrunkGrowth", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f, EditCondition = "bApicalUseChildGradient == true", EditConditionHides))
	FPVFloatRamp ApicalPriorityChildGradient;

	UPROPERTY(EditAnywhere, Category="TrunkGrowth", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp AxillaryPriorityGradient;

	UPROPERTY(EditAnywhere, Category="TrunkGrowth", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f, EditCondition = "bAxillaryUseChildGradient == true", EditConditionHides))
	FPVFloatRamp AxillaryPriorityChildGradient;

	FPVTrunkGrowthParams()
	{
		InitializeLinearCurve(ApicalPriorityGradient);
		InitializeLinearCurve(ApicalPriorityChildGradient);
		InitializeLinearCurve(AxillaryPriorityGradient);
		InitializeLinearCurve(AxillaryPriorityChildGradient);
	}

private:
	static void InitializeLinearCurve(FPVFloatRamp& Curve)
	{
		if (FRichCurve* RichCurve = Curve.GetRichCurve())
		{
			RichCurve->Reset();
			const FKeyHandle Handle0 = RichCurve->AddKey(0.0f, 0.0f);
			const FKeyHandle Handle1 = RichCurve->AddKey(1.0f, 1.0f);

			RichCurve->SetKeyInterpMode(Handle0, RCIM_Linear);
			RichCurve->SetKeyInterpMode(Handle1, RCIM_Linear);
		}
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

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence" , meta=(UIMin=1, UIMax=50))
	int Threshold = 20;

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence")
	EPVAbscissionMode Mode = EPVAbscissionMode::Kill;

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence" , meta=(UIMin=1, UIMax=50, EditCondition = "Mode == EPVAbscissionMode::Kill"))
	int AbscissionMin = 1;

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence" , meta=(UIMin=1, UIMax=50, EditCondition = "Mode == EPVAbscissionMode::Kill"))
	int AbscissionMax = 5;

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence" , meta=(UIMin=0.0f, UIMax=1.0f, EditCondition = "Mode == EPVAbscissionMode::Degrade"))
	float DegradationAmount = 0;

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence" , meta=(UIMin=0.0f, UIMax=1.0f))
	float ScaleRetention = 0;

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence" ,  meta=(ToolTip = "Reset the age for resume growth, When reset is false the age of incoming skeleton is resumed."))
	bool bAgeReset = true;
};

USTRUCT()
struct FPVLightSenescenceParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere , Category = "Senesence | Light Senescence" , meta=(UIMin=0.0f, UIMax=1.0f))
	float Threshold = 0.33f;

	UPROPERTY(EditAnywhere , Category = "Senesence | Light Senescence" , meta=(UIMin=1, UIMax=50))
	int AbscissionMin = 1;

	UPROPERTY(EditAnywhere , Category = "Senesence | Light Senescence" , meta=(UIMin=1, UIMax=50))
	int AbscissionMax = 5;
	
	UPROPERTY(EditAnywhere , Category = "Senesence | Light Senescence" , meta=(UIMin=0.0f, UIMax=1.0f))
	float ScaleRetention = 0;
};

USTRUCT()
struct FPVGrowerBranchingWithTargets
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerSettingsTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "Branching", meta = (ShowOnlyInnerProperties))
	FPVBranchingParams Params;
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
struct FPVGrowerRandomAngleWithTargets
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerSettingsTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta = (ShowOnlyInnerProperties))
	FPVRandomAngleParams Params;
};

USTRUCT()
struct FPVGrowerPhyllotaxyWithTargets
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere , Category = "Targets", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerSettingsTargetInfo Targets;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta = (ShowOnlyInnerProperties))
	FPVGrowerPhyllotaxyParams Params;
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

public:
	UPROPERTY(EditAnywhere , Category = "Basic" , meta=(UIMin=1.0f, UIMax=45.0f, PCG_Overridable))
	uint32 GrowthCycles = 1;
	
	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerPhyllotaxyParams Phyllotaxy;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta =(PCG_NotOverridable))
	bool bBranchPhyllotaxySameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy" , meta = (EditCondition = "bBranchPhyllotaxySameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVGrowerPhyllotaxyParams BranchPhyllotaxy;
	
	UPROPERTY(EditAnywhere , Category = "Phyllotaxy", meta =(PCG_NotOverridable))
	bool bLeafPhyllotaxySameAsBranch = true;

	UPROPERTY(EditAnywhere , Category = "Phyllotaxy" , meta = (EditCondition = "bLeafPhyllotaxySameAsBranch == false" , EditConditionHides, PCG_NotOverridable))
	FPVGrowerPhyllotaxyParams LeafPhyllotaxy;

	UPROPERTY(EditAnywhere , Category = "Axial", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVAxialParams AxialParams;

	UPROPERTY(EditAnywhere , Category = "Lateral", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVLateralParams LateralParams;
	
	UPROPERTY(EditAnywhere , Category = "Trunk Growth", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVTrunkGrowthParams TrunkGrowth;

	UPROPERTY(EditAnywhere , Category = "Branching", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVBranchingParams Branching;

	UPROPERTY(EditAnywhere , Category = "Branching", meta =(PCG_NotOverridable))
	bool bBranchBranchingConditionSameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Branching" , meta = (EditCondition = "bBranchBranchingConditionSameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVBranchingParams BranchBranching;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVPhototropismParams Phototropism;

	UPROPERTY(EditAnywhere , Category = "Phototropism", meta =(PCG_NotOverridable))
	bool bBranchPhototropismSameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "Phototropism" , meta = (EditCondition = "bBranchPhototropismSameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVPhototropismParams BranchPhototropism;

	UPROPERTY(EditAnywhere , Category = "Gravity", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVGrowerGravityParams GravityParams;

	UPROPERTY(EditAnywhere, Category = "Leaf Growth", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVLeafGrowthParams LeafGrowth;

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta =(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVRandomAngleParams RandomAngle;

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta =(PCG_NotOverridable))
	bool bBranchRandomAngleSameAsTrunk = true;

	UPROPERTY(EditAnywhere , Category = "RandomAngle", meta = (EditCondition = "bBranchRandomAngleSameAsTrunk == false" , EditConditionHides, PCG_NotOverridable))
	FPVRandomAngleParams BranchRandomAngle;

	UPROPERTY(EditAnywhere, Category = "Senesence", meta =(PCG_NotOverridable))
	bool bSenescence = true;

	UPROPERTY(EditAnywhere , Category = "Senesence | Age Senescence", meta =(ShowOnlyInnerProperties, PCG_NotOverridable, EditCondition = bSenescence))
	FPVAgeSenescenceParams AgeSenescence;

	UPROPERTY(EditAnywhere , Category = "Senesence | Light Senescence", meta =(ShowOnlyInnerProperties, PCG_NotOverridable, EditCondition = bSenescence))
	FPVLightSenescenceParams LightSenescence;

	UPROPERTY()
	FPVGuideParams GuideSettings;

	UPROPERTY(EditAnywhere , Category = "Collider", meta =(PCG_NotOverridable))
	TArray<FPVColliderParams> ColliderSettings;

	/** Leaf mesh used as a light occluder during each growth cycle.
	 *  Geometry is pre-calculated when this is set; only per-leaf instance
	 *  transforms are computed at runtime. */
	UPROPERTY(EditAnywhere, Category = "Leaf Growth", meta=(PCG_NotOverridable))
	TSoftObjectPtr<UStaticMesh> LeafMesh;

	/** Pre-calculated vertex/index data for LeafMesh.
	 *  Populated by PostEditChangeProperty or lazily on first growth cycle. */
	mutable FPVLeafMeshGeometry CachedLeafMeshGeometry;

	UPROPERTY(EditAnywhere , Category = "Basic", meta =(PCG_NotOverridable))
	uint32 RandomSeed = 0;

	void GetPhyllotaxy(FPVGrowerPhyllotaxyParams& OutPhyllotaxy, int Generation) const;

	float GetPhyllotaxyAngle(const FPVGrowerPhyllotaxyParams& InPhyllotaxy) const;

	void GetBranching(FPVBranchingParams& OutBranching, int Generation) const;

	void GetPhototropism(FPVPhototropismParams& OutPhototropism, int Generation) const;

	void GetRandomAngle(FPVRandomAngleParams& OutRandomAngle, int Generation) const;
};