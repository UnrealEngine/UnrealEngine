// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Sculpting/MeshBrushOpBase.h"
#include "Sculpting/MeshSmoothingBrushOps.h"
#include "VectorTypes.h"

#include "HeightBrushes.generated.h"

namespace UE::MeshPartition
{
	class UHeightSculptToolProperties;
}

UCLASS()
class UMeshHeightSculptBrushOpProps : public UMeshSculptBrushOpProps
{
	GENERATED_BODY()

public:
	/** Strength of the Brush */
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta = (DisplayName = "Strength", UIMin = "0.0", UIMax = "10.", ClampMin = "0.0", ClampMax = "10.", ModelingQuickEdit, ModelingQuickSettings = 200))
	float Strength = 0.5;

	/** Amount of falloff to apply */
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta = (DisplayName = "Falloff", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0"))
	float Falloff = 0.85f;

	virtual float GetStrength() override { return Strength; }
	virtual float GetFalloff() override { return Falloff; }
	virtual void SetStrength(float NewStrength) override { Strength = NewStrength; }
	virtual void SetFalloff(float NewFalloff) override { Falloff = NewFalloff; }

	virtual bool SupportsStrengthPressure() override { return true; }
};

UCLASS()
class UMeshHeightSculptFlattenBrushOpProps : public UMeshHeightSculptBrushOpProps
{
	GENERATED_BODY()

public:
	/** Whether to flatten to the target plane/sphere (set by the gizmo). Otherwise, flatten based on the stroke start position. */
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta = (DisplayName = "To Target"))
	bool bFlattenToTarget = false;

	/** Control whether effect of brush should be limited to one side of the plane/sphere.  */
	UPROPERTY(EditAnywhere, Category = HeightBrush)
	EPlaneBrushSideMode WhichSide = EPlaneBrushSideMode::BothSides;

	/** Snap the per-stroke flattening plane to global height multiples of this value (if non-zero). */
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta=(ClampMin="0.0", EditCondition="!bFlattenToTarget"))
	float ZGridSnap = 0.f;

	/** Radius of sphere to which to set the height of vertices, if using sphere reference surface.  */
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta=(EditCondition="bFlattenToTarget"))
	double SphereRadius = 10000.0;
};

// Erosion (slope) brush properties
UCLASS()
class UMeshHeightSculptSlopeErodeBrushOpProps : public UMeshSculptBrushOpProps
{
	GENERATED_BODY()

public:

	/** Strength of the Brush */
	UPROPERTY(EditAnywhere, Category = SmoothBrush, meta = (DisplayName = "Strength", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0", ModelingQuickEdit, ModelingQuickSettings = 200))
	float Strength = 0.5;

	/** Amount of falloff to apply (0.0 - 1.0) */
	UPROPERTY(EditAnywhere, Category = SmoothBrush, meta = (DisplayName = "Falloff", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0"))
	float Falloff = 0.5;
	
	// Desired maximum slope angle in degrees
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta=(ClampMin=0, ClampMax=89, Units="Degrees"))
	double SlopeThreshold = 30;

	// Number of times to apply sloping per brush application
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta=(ClampMin = 1, UIMax = 50))
	int32 Iterations = 20;

	// Downward strength of erode. Positive erode strength creates mountain-like ridges; negative erode strength will pull up hills.
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta = (ClampMin = -1, ClampMax = 1))
	double ErodeStrength = .5;

	// Amount of smoothing to blend into the brush; a value of 1 will apply only smoothing and no erosion/sloping
	UPROPERTY(EditAnywhere, Category = HeightBrush, meta = (ClampMin = 0, ClampMax = 1))
	double SmoothingBlend = 0.;


	virtual float GetStrength() override { return Strength; }
	virtual void SetStrength(float NewStrength) override { Strength = FMathf::Clamp(NewStrength, 0.0f, 1.0f); }
	virtual float GetFalloff() override { return Falloff; }
	virtual bool SupportsStrengthPressure() override { return true; }

};

UCLASS(MinimalAPI)
class UHeightSmoothBrushOpProps : public UBaseSmoothBrushOpProps
{
	GENERATED_BODY()
public:
	/** Strength of the Brush */
	UPROPERTY(EditAnywhere, Category = SmoothBrush, meta = (DisplayName = "Strength", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0", ModelingQuickEdit, ModelingQuickSettings = 200))
	float Strength = 0.5;

	/** Amount of falloff to apply (0.0 - 1.0) */
	UPROPERTY(EditAnywhere, Category = SmoothBrush, meta = (DisplayName = "Falloff", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0"))
	float Falloff = 0.5;

	UPROPERTY(EditAnywhere, Category = SmoothBrush, meta = (ClampMin = 1, UIMax = 50))
	int32 Iterations = 1;

	virtual float GetStrength() override { return Strength; }
	virtual void SetStrength(float NewStrength) override { Strength = FMathf::Clamp(NewStrength, 0.0f, 1.0f); }
	virtual float GetFalloff() override { return Falloff; }
	virtual int32 GetIterations() override { return Iterations; }
};



UCLASS(MinimalAPI)
class USecondaryHeightSmoothBrushOpProps : public UBaseSmoothBrushOpProps
{
	GENERATED_BODY()
public:
	/** Strength of the Brush */
	UPROPERTY(EditAnywhere, Category = ShiftSmoothBrush, meta = (DisplayName = "Strength", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0"))
	float Strength = 0.5;

	/** Amount of falloff to apply */
	UPROPERTY(EditAnywhere, Category = ShiftSmoothBrush, meta = (DisplayName = "Falloff", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0"))
	float Falloff = 0.5;

	UPROPERTY(EditAnywhere, Category = ShiftSmoothBrush, meta = (ClampMin = 1, UIMax = 50))
	int32 Iterations = 1;

	virtual float GetStrength() override { return Strength; }
	virtual void SetStrength(float NewStrength) override { Strength = FMathf::Clamp(NewStrength, 0.0f, 1.0f); }
	virtual float GetFalloff() override { return Falloff; }
	virtual int32 GetIterations() override { return Iterations; }
};


UCLASS(MinimalAPI)
class UHeightBigSmoothBrushOpProps : public UBaseSmoothBrushOpProps
{
	GENERATED_BODY()
public:
	/** Strength of the Brush */
	UPROPERTY(EditAnywhere, Category = BigSmoothBrush, meta = (DisplayName = "Strength", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0", ModelingQuickEdit, ModelingQuickSettings = 200))
	float Strength = 0.5;

	/** Amount of falloff to apply */
	UPROPERTY(EditAnywhere, Category = BigSmoothBrush, meta = (DisplayName = "Falloff", UIMin = "0.0", UIMax = "1.0", ClampMin = "0.0", ClampMax = "1.0"))
	float Falloff = 0.5;

	/** Internal solve quality. Note: Higher values don't smooth more strongly per stamp; it will just reduce any artifacts in the result. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = BigSmoothBrush, meta = (DisplayName = "Solver Iterations", ClampMin = 1, UIMax = 8))
	int32 Iterations = 2;

	/** How firmly the brush holds its outer edge to the original surface. Higher values give a 'stiffer' falloff, which may help keep better continuity at the brush boundary. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = BigSmoothBrush, meta = (ClampMin = "0.05", UIMin = "0.5", UIMax = "30.0", ClampMax = "100.0"))
	float FalloffStiffness = 16.0f;

	/** Adjusts how much of the brush's falloff area is free to move. Higher values let more of the area smooth while still easing off softly right at the edge; lower values hold more of it in place.
	  * Works together with Falloff Stiffness. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = BigSmoothBrush, meta = (ClampMin = "1.0", UIMin = "1.0", UIMax = "4.0", ClampMax = "4.0"))
	float FalloffStiffnessCurve = 4.0f;

	virtual float GetStrength() override { return Strength; }
	virtual void SetStrength(float NewStrength) override { Strength = FMathf::Clamp(NewStrength, 0.0f, 1.0f); }
	virtual float GetFalloff() override { return Falloff; }
	virtual int32 GetIterations() override { return Iterations; }
};


namespace UE::Geometry
{
class FHeightBrushOpBase : public FMeshSculptBrushOp
{
public:
	
	FHeightBrushOpBase(UE::MeshPartition::UHeightSculptToolProperties* HeightSculptPropertiesIn);

	virtual EBrushRegionType GetBrushRegionType() const override
	{
		return IsSphereBrush() ? EBrushRegionType::CylinderOnSphere : EBrushRegionType::InfiniteCylinder;
	}

	//~ Note: aside from the visual feedback, plane height brushes use the stamp alignment
	//~  to figure out the plane that they are working in
	virtual EStampAlignmentType GetStampAlignmentType() const override
	{
		return IsSphereBrush() ? EStampAlignmentType::ReferenceSphere : EStampAlignmentType::ReferencePlane;
	}

	virtual bool IgnoreZeroMovements() const override
	{
		return false;
	}

	virtual bool UseLastStampFrameOnZeroMovement() const override
	{
		return true;
	}

	UE_DEPRECATED_OVERRIDE(5.7, "Deprecated in favor of SupportsStrokeType to provide more fine grained description of what strokes brushes support.")
	virtual bool SupportsVariableSpacing() const override
	{
		return true;
	}

	virtual EReferencePlaneType GetReferencePlaneType() const override
	{
		return IsSphereBrush() ? EReferencePlaneType::WorkPlane : EReferencePlaneType::None;
	}

	virtual void BeginStroke(const FDynamicMesh3* Mesh, const FSculptBrushStamp& Stamp, const TArray<int32>& InitialVertices) override
	{
		SphereFrame = CurrentOptions.ConstantReferencePlane;
	}

protected:
	bool IsSphereBrush() const;

	// Used when using sphere reference surface
	FFrame3d SphereFrame;

private:
	// Shared property struct that can be accessed in addition to the brush-specific one
	TWeakObjectPtr<UE::MeshPartition::UHeightSculptToolProperties> HeightSculptProperties;
};

class FHeightSculptBrushOp : public FHeightBrushOpBase
{
public:
	FHeightSculptBrushOp(UE::MeshPartition::UHeightSculptToolProperties* HeightSculptPropertiesIn)
		: FHeightBrushOpBase(HeightSculptPropertiesIn)
	{}

	virtual bool SupportsStrokeType(EMeshSculptStrokeType StrokeType) const override
	{
		switch (StrokeType)
		{
		case EMeshSculptStrokeType::Airbrush:
		case EMeshSculptStrokeType::Dots:
		case EMeshSculptStrokeType::Spacing:
			return true;
		default:
			return false;
		}
	}

	virtual bool UsesAlpha() const override { return true; }

	virtual void ApplyStamp(const FDynamicMesh3* SrcMesh, const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices, TArray<FVector3d>& NewPositionsOut) override;

	static UClass* GetPropertiesClass() { return UMeshHeightSculptBrushOpProps::StaticClass(); }
};

class FHeightSmoothBrushOp : public FHeightBrushOpBase
{
public:
	FHeightSmoothBrushOp(UE::MeshPartition::UHeightSculptToolProperties* HeightSculptPropertiesIn)
		: FHeightBrushOpBase(HeightSculptPropertiesIn)
	{}

	virtual void ApplyStamp(const FDynamicMesh3* SrcMesh, const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices, TArray<FVector3d>& NewPositionsOut) override;

	static UClass* GetPropertiesClass(bool bPrimaryBrush);
};

// Multigrid height-smoothing brush, w/ solve constrained to height ray directions
class FHeightBigSmoothBrushOp : public FHeightBrushOpBase
{
public:
	FHeightBigSmoothBrushOp(UE::MeshPartition::UHeightSculptToolProperties* HeightSculptPropertiesIn)
		: FHeightBrushOpBase(HeightSculptPropertiesIn)
	{}

	void SetMultiGridData(const UE::Geometry::BrushMultiGridSmoothing::FBrushMultiGridData* InData) { MultiGridData = InData; }

	virtual void ApplyStamp(const FDynamicMesh3* SrcMesh, const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices, TArray<FVector3d>& NewPositionsOut) override;

	static UClass* GetPropertiesClass() { return UHeightBigSmoothBrushOpProps::StaticClass(); }

private:
	const UE::Geometry::BrushMultiGridSmoothing::FBrushMultiGridData* MultiGridData = nullptr;
};

class FHeightFlattenBrushOp : public FHeightBrushOpBase
{
public:
	FHeightFlattenBrushOp(UE::MeshPartition::UHeightSculptToolProperties* HeightSculptPropertiesIn)
		: FHeightBrushOpBase(HeightSculptPropertiesIn)
	{}

	// Reference plane is required for the To Target flattening mode
	virtual EReferencePlaneType GetReferencePlaneType() const override;

	virtual void BeginStroke(const FDynamicMesh3* Mesh, const FSculptBrushStamp& Stamp, 
		const TArray<int32>& InitialVertices) override;

	virtual void ApplyStamp(const FDynamicMesh3* SrcMesh, const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices, TArray<FVector3d>& NewPositionsOut) override;

	static UClass* GetPropertiesClass() { return UMeshHeightSculptFlattenBrushOpProps::StaticClass(); }

private:
	// Used when using plane reference surface
	FFrame3d StrokePlane;

	// Used when using sphere reference surface
	double StrokeHeight = 0.0;
};

class FSlopeErodeBrushOp : public FHeightBrushOpBase
{
public:
	FSlopeErodeBrushOp(UE::MeshPartition::UHeightSculptToolProperties* HeightSculptPropertiesIn)
		: FHeightBrushOpBase(HeightSculptPropertiesIn)
	{
	}

	virtual void ApplyStamp(const FDynamicMesh3* SrcMesh, const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices, TArray<FVector3d>& NewPositionsOut) override;

	static UClass* GetPropertiesClass() { return UMeshHeightSculptSlopeErodeBrushOpProps::StaticClass(); }
};

}//end UE::Geometry
