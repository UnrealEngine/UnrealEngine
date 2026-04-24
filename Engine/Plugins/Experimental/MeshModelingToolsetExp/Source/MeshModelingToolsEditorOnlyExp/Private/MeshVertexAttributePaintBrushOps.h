// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshVertexAttributePaintToolBase.h"
#include "Sculpting/MeshBrushOpBase.h"

#include "MeshVertexAttributePaintBrushOps.generated.h"

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FMeshVertexAttributePaintToolBrushOpBase : public FMeshSculptBrushOp
{
public:

	// falloff as a function of position 
	using FalloffFunction = TFunction<float(const FVector&)>;

	// not supported for this kind of brush op
	virtual void ApplyStamp(
		const FDynamicMesh3* Mesh,
		const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices,
		TArray<FVector3d>& NewColorsOut) override
	{
		check(false);
	}


	virtual void ApplyStampByVertices(
		const FDynamicMesh3* Mesh,
		const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut) = 0;

	/** If bApplyRadiusLimit is enabled, only vertices within the stamp radius are considered */
	bool bApplyRadiusLimit = true;

	virtual bool IgnoreZeroMovements() const override;

	virtual bool WantsBorderVerticesExpanded() const { return false; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// Erase Brush
// 

UCLASS(MinimalAPI)
class UMeshVertexAttributePaintToolEraseBrushOpProps : public UMeshSculptBrushOpProps
{
	GENERATED_BODY()
public:
	// TODO: This AttributeValue is not currenly connected to the UI (jira UE-198413)
	/** Attribute to set as Erased value */
	UPROPERTY(EditAnywhere, Category = EraseBrush, meta = (DisplayName = "Erase Attribute", UIMin = 0))
	double AttributeValue = 0;

	virtual double GetAttribute() { return AttributeValue; }

	virtual float GetFalloff() override { return 0.0f; }
};



class FMeshVertexAttributePaintToolEraseBrushOp : public FMeshVertexAttributePaintToolBrushOpBase
{
public:

	virtual void ApplyStampByVertices(
		const FDynamicMesh3* Mesh,
		const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut) override;

};



////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// Smooth Brush
// 

UCLASS(MinimalAPI)
class UMeshVertexAttributePaintToolSmoothBrushOpProps : public UMeshSculptBrushOpProps
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = PaintBrush, meta = (DisplayName = "Strength", UIMin = "0.0", UIMax = "10.", ClampMin = "0.0", ClampMax = "10."))
	float Strength = 0.5;

	virtual float GetStrength() override { return Strength; }
	virtual void SetStrength(float NewStrength) override { Strength = NewStrength; }

	virtual float GetFalloff() override { return 0.0f; }
};


class FMeshVertexAttributePaintToolSmoothBrushOp : public FMeshVertexAttributePaintToolBrushOpBase
{
public:

	virtual void ApplyStampByVertices(
		const FDynamicMesh3* Mesh,
		const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut) override;

	static void ApplyStampByVerticesStatic(
		const FDynamicMesh3* Mesh,
		const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut,
		bool bApplyRadiusLimit,
		TSharedPtr<FMeshSculptFallofFunc> FalloffFunc = {});

	static void ApplyToVerticesStatic(
		const FDynamicMesh3* Mesh,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut,
		const double SmoothingFactor,
		bool bApplyRadiusLimit,
		const FVector Center,
		const float Radius, 
		FalloffFunction FalloffFunc = {});

	virtual bool WantsBorderVerticesExpanded() const override { return true; }
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// this brush leverage EMeshVertexAttributePaintToolEditOperation to decide how to paint the vertex attribute 
UCLASS(MinimalAPI)
class UMeshVertexAttributePaintToolPaintBrushOpProps : public UMeshSculptBrushOpProps
{
	GENERATED_BODY()

public:
	/** The Attribute that will be assigned to triangles within the brush region */
	UPROPERTY(EditAnywhere, Category = PaintBrush, meta = (DisplayName = "Value", UIMin = 0))
	double AttributeValue = 1;

	UPROPERTY(EditAnywhere, Category = PaintBrush, meta = (DisplayName = "Strength", UIMin = "0.0", UIMax = "10.", ClampMin = "0.0", ClampMax = "10."))
	float Strength = 1.0;

	UPROPERTY(EditAnywhere, Category = PaintBrush, meta = (UIMin = "0.0", UIMax = "1.", ClampMin = "0.0", ClampMax = "1."))
	float Falloff = 0;

	virtual double GetAttribute() { return AttributeValue; }
	virtual float GetStrength() override { return Strength; }
	virtual void SetStrength(float NewStrength) override { Strength = NewStrength; }

	virtual void SetFalloff(float NewFalloff) { Falloff = FMath::Clamp(NewFalloff, 0.f, 1.f); }
	virtual float GetFalloff() override { return Falloff; }

	EMeshVertexAttributePaintToolEditOperation EditOperation = EMeshVertexAttributePaintToolEditOperation::Add;
};

class FMeshVertexAttributePaintToolPaintBrushOp : public FMeshVertexAttributePaintToolBrushOpBase
{
public:

	virtual void ApplyStampByVertices(
		const FDynamicMesh3* Mesh,
		const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut) override;

	static void ApplyStampByVerticesStatic(
		const FDynamicMesh3* Mesh,
		const FSculptBrushStamp& Stamp,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut,
		EMeshVertexAttributePaintToolEditOperation EditOperation,
		const double ToolValue,
		bool bApplyRadiusLimit,
		TSharedPtr<FMeshSculptFallofFunc> FalloffFunc = {});

	static void ApplyToVerticesStatic(
		const FDynamicMesh3* Mesh,
		const TArray<int32>& Vertices,
		TArray<double>& NewAttributesOut,
		EMeshVertexAttributePaintToolEditOperation EditOperation,
		const double ToolValue,
		bool bApplyRadiusLimit,
		const FVector Center, 
		const float Radius, 
		FalloffFunction FalloffFunc = {});
};
