// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "CoreMinimal.h"
#include "Dataflow/DataflowEngine.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "UDynamicMesh.h"
#include "Dataflow/DataflowSelection.h"
#include "Math/MathFwd.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Dataflow/DataflowPlane.h"
#include "Dataflow/DataflowPoints.h"
#include "Dataflow/DataflowPrimitiveTypes.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/DataflowGeneratorNodes.h"
#include "Dataflow/DataflowMesh.h"

#include "DataflowColorNodes.generated.h"

/**
* Make a color
*/
USTRUCT(meta = (DataflowColor))
struct FMakeLiteralColorDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMakeLiteralColorDataflowNode, "MakeLiteralColor", "Generators|Color", "random")

private:
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowOutput, EditCondition = "!bRandom"));
	FLinearColor LinearColor = FLinearColor::White;

	UPROPERTY(meta = (DataflowOutput))
	FColor Color = FColor::White;

	UPROPERTY(EditAnywhere, Category = "Random");
	bool bRandom = false;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (EditCondition = "bRandom"));
	bool bPseudoRandom = false;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (EditCondition = "bRandom"));
	int32 RandomSeed = 0;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (EditCondition = "bRandom"));
	bool bDeterministic = false;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FMakeLiteralColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Make a color using the HSL color space
*/
USTRUCT(meta = (DataflowColor))
struct FMakeLiteralColorHSLDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMakeLiteralColorHSLDataflowNode, "MakeLiteralColorHSL", "Generators|Color", "")

private:
	UPROPERTY(EditAnywhere, Category = "HSL", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 360.0, ClampMax = 360.0, ForceUnits = "deg"))
	float Hue = 0.f;

	UPROPERTY(EditAnywhere, Category = "HSL", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	float Saturation = 100.f;

	UPROPERTY(EditAnywhere, Category = "HSL", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	float Lightness = 50.f;

	UPROPERTY(meta = (DataflowOutput))
	FLinearColor LinearColor = FLinearColor::White;

	UPROPERTY(meta = (DataflowOutput))
	FColor Color = FColor::White;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FMakeLiteralColorHSLDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Make a color palette
*/
USTRUCT(meta = (DataflowColor))
struct FMakeColorPaletteDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMakeColorPaletteDataflowNode, "MakeColorPalette", "Generators|ColorPalette", "")

private:
	UPROPERTY(EditAnywhere, Category = "Color")
	TArray<FLinearColor> Color;

	UPROPERTY(meta = (DataflowOutput))
	TArray<FLinearColor> ColorPalette;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FMakeColorPaletteDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Convert LinearColor to FColor
*/
USTRUCT(meta = (DataflowColor))
struct FColorToFColorDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FColorToFColorDataflowNode, "ColorToFColor", "Color|Utilities", "linear rgb")

private:
	UPROPERTY(meta = (DataflowInput));
	FLinearColor LinearColor = FLinearColor::White;

	UPROPERTY(meta = (DataflowOutput));
	FColor Color = FColor::White;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FColorToFColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
 };

/**
* Convert FColor to LinearColor
*/
USTRUCT(meta = (DataflowColor))
struct FFColorToColorDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FFColorToColorDataflowNode, "FColorToColor", "Color|Utilities", "linear rgb")

private:
	UPROPERTY(meta = (DataflowInput));
	FColor Color = FColor::White;

	UPROPERTY(meta = (DataflowOutput));
	FLinearColor LinearColor = FLinearColor::White;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FFColorToColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Get a color from a palette
*/
USTRUCT(meta = (DataflowColor))
struct FGetColorFromPaletteDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FGetColorFromPaletteDataflowNode, "GetColorFromPalette", "Utilities|ColorPalette", "linear rgb")

private:
	UPROPERTY(meta = (DataflowInput));
	TArray<FLinearColor> ColorPalette;

	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, UIMin = 0, ClampMin = 0));
	int32 Index = 0;

	UPROPERTY(meta = (DataflowOutput));
	FLinearColor LinearColor = FLinearColor::White;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FGetColorFromPaletteDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Make a random color palette
*/
USTRUCT(meta = (DataflowColor))
struct FMakeRandomColorPaletteHSLDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMakeRandomColorPaletteHSLDataflowNode, "MakeRandomColorPaletteHSL", "Generators|ColorPalette", "")

private:
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, UIMin = 1, ClampMin = 1, DisplayName = "Number of Colors"));
	int32 NumColors = 5;

	UPROPERTY(EditAnywhere, Category = "Random");
	bool bUsePseudoRandom = false;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput));
	int32 RandomSeed = 0;

	UPROPERTY(EditAnywhere, Category = "Random");
	bool bDeterministic = false;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 360.0, ClampMax = 360.0, ForceUnits = "deg"))
	float HueRandomMin = 0.f;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 360.0, ClampMax = 360.0, ForceUnits = "deg"))
	float HueRandomMax = 360.f;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	float SaturationRandomMin = 0.f;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	float SaturationRandomMax = 100.f;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	float LightnessRandomMin = 50.f;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = 0.0, ClampMin = 0.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	float LightnessRandomMax = 50.f;

	UPROPERTY(EditAnywhere, Category = "Filter", meta = (DisplayName = "Check for uniqueness"));
	bool bFilter = false;

	UPROPERTY(EditAnywhere, Category = "Filter", meta = (DataflowInput, EditCondition = "bFilter"));
	float Tolerance = 0.25f;

	UPROPERTY(meta = (DataflowOutput))
	TArray<FLinearColor> ColorPalette;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FMakeRandomColorPaletteHSLDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Make a color palette from a texture
*/
USTRUCT(meta = (DataflowColor))
struct FMakeColorPaletteFromTextureDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMakeColorPaletteFromTextureDataflowNode, "MakeColorPaletteFromTexture", "Generators|ColorPalette", "")

private:
	/** Texture to get colors from */
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UTexture2D> Texture = nullptr;

	/** Tolerance used to distinguish unique colors, 
	    Tolerance is the distance in threshold between the colors in Euclidean space,
		bigger tolerance means bigger distance */
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, UIMin = 0.01, ClampMin = 0.01))
	double Tolerance = 0.5;

	/** Output color palette */
	UPROPERTY(meta = (DataflowOutput))
	TArray<FLinearColor> ColorPalette;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FMakeColorPaletteFromTextureDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Set vertex color on a mesh
*/
USTRUCT(meta = (DataflowColor))
struct FSetVertexColorOnMeshDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FSetVertexColorOnMeshDataflowNode, "SetVertexColorOnMesh", "Color", "")

private:
	/** Mesh to change the vertex color on */
	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowIntrinsic, DataflowPassthrough = "Mesh"))
	TObjectPtr<UDataflowMesh> Mesh = nullptr;

	/** Vertex selection specifying the vertices to color */
	UPROPERTY(meta = (DataflowInput))
	FDataflowVertexSelection VertexSelection;

	/** Color for the vertices */
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput))
	FLinearColor Color = FLinearColor::White;

	/** Palette the get the color from */
	UPROPERTY(meta = (DataflowInput))
	TArray<FLinearColor> ColorPalette;

	/** Index for the color in the palette */
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, UIMin = 0, ClampMin = 0))
	int32 Index = 0;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FSetVertexColorOnMeshDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Get mean value from palette
*/
USTRUCT(meta = (DataflowColor))
struct FGetMeanColorDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FGetMeanColorDataflowNode, "GetMeanColor", "Generators|Color", "")

private:
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, DataflowIntrinsic))
	TArray<FLinearColor> ColorPalette;

	UPROPERTY(meta = (DataflowOutput))
	FLinearColor MeanColor = FLinearColor::Black;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FGetMeanColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Get median value from palette
*/
USTRUCT(meta = (DataflowColor))
struct FGetMedianColorDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FGetMedianColorDataflowNode, "GetMedianColor", "Generators|Color", "")

private:
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, DataflowIntrinsic))
	TArray<FLinearColor> ColorPalette;

	UPROPERTY(meta = (DataflowOutput))
	FLinearColor MedianColor = FLinearColor::Black;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FGetMedianColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

/**
* Make a random color palette from a reference color
*/
USTRUCT(meta = (DataflowColor))
struct FMakeRandomColorPaletteFromReferenceColorHSLDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMakeRandomColorPaletteFromReferenceColorHSLDataflowNode, "MakeRandomColorPaletteFromReferenceColorHSL", "Generators|ColorPalette", "")

private:
	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, UIMin = 1, ClampMin = 1, DisplayName = "Reference Color"));
	FLinearColor ReferenceColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, Category = "Color", meta = (DataflowInput, UIMin = 1, ClampMin = 1, DisplayName = "Number of Colors"));
	int32 NumColors = 5;

	UPROPERTY(EditAnywhere, Category = "Random");
	bool bUsePseudoRandom = false;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput));
	int32 RandomSeed = 0;

	UPROPERTY(EditAnywhere, Category = "Random");
	bool bDeterministic = false;

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = -360.0, ClampMin = -360.0, UIMax = 360.0, ClampMax = 360.0, ForceUnits = "deg"))
	FVector2D HueRandomRange = FVector2D(-10.0, 10.0);

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = -100.0, ClampMin = -100.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	FVector2D SaturationRandomRange = FVector2D(-10.0, 10.0);

	UPROPERTY(EditAnywhere, Category = "Random", meta = (DataflowInput, UIMin = -100.0, ClampMin = -100.0, UIMax = 100.0, ClampMax = 100.0, ForceUnits = "percent"))
	FVector2D LightnessRandomRange = FVector2D(0.0);

	UPROPERTY(EditAnywhere, Category = "Filter", meta = (DisplayName = "Check for uniqueness"));
	bool bFilter = false;

	/** Tolerance used to distinguish unique colors,
		Tolerance is the distance in threshold between the colors in Euclidean space,
		bigger tolerance means bigger distance */
	UPROPERTY(EditAnywhere, Category = "Filter", meta = (DataflowInput, UIMin = 0.01, ClampMin = 0.01, EditCondition = "bFilter"));
	double Tolerance = 0.25;

	UPROPERTY(meta = (DataflowOutput))
	TArray<FLinearColor> ColorPalette;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

public:
	FMakeRandomColorPaletteFromReferenceColorHSLDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};

namespace UE::Dataflow
{
	void DataflowColorNodes();
}


