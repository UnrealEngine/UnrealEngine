// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowColorNodes.h"
#include "Dataflow/DataflowCore.h"

#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Templates/SharedPointer.h"
#include "UObject/UnrealTypePrivate.h"
#include "StaticMeshAttributes.h"
#include "Materials/Material.h"
#include "EngineGlobals.h"
#include "Dataflow/DataflowUtils.h"
#include "GeometryCollection/Facades/PointsFacade.h"
#include "Dataflow/DataflowAnyTypeRegistry.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowEngineUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowColorNodes)

#define LOCTEXT_NAMESPACE "GeometryCollectionMakeNodes"

namespace UE::Dataflow
{
	void DataflowColorNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeLiteralColorDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeColorPaletteDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FColorToFColorDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FFColorToColorDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGetColorFromPaletteDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeLiteralColorHSLDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeRandomColorPaletteHSLDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeColorPaletteFromTextureDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FSetVertexColorOnMeshDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGetMeanColorDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGetMedianColorDataflowNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FMakeRandomColorPaletteFromReferenceColorHSLDataflowNode);

		// Deprecated

		// 
		static const FLinearColor CDefaultNodeBodyTintColor = FLinearColor(0.f, 0.f, 0.f, 0.5f);
		static const float CDefaultWireThickness = 1.5f;

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Color", FLinearColor(0.27567f, 0.988f, 0.311028f), CDefaultNodeBodyTintColor);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("ColorPalette", FLinearColor(0.27567f, 0.988f, 0.311028f), CDefaultNodeBodyTintColor);
//		DATAFLOW_REGISTER_CATEGORY_ICON_BY_CATEGORY()

		UE_DATAFLOW_REGISTER_AUTOCONVERT(FLinearColor, FColor, FColorToFColorDataflowNode);
		UE_DATAFLOW_REGISTER_AUTOCONVERT(FColor, FLinearColor, FFColorToColorDataflowNode);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FMakeLiteralColorDataflowNode::FMakeLiteralColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterOutputConnection(&LinearColor);
	RegisterOutputConnection(&Color);
}

void FMakeLiteralColorDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&LinearColor) ||
		Out->IsA(&Color))
	{
		FLinearColor OutColor = LinearColor;

		if (bRandom)
		{
			FRandomStream RandomStream;

			if (bDeterministic)
			{
				RandomStream.Initialize(RandomSeed);
			}
			else
			{
				RandomStream.GenerateNewSeed();
			}

			if (bPseudoRandom)
			{
				OutColor = UE::Dataflow::Color::MakePseudoRandomColor(RandomSeed + 119);
			}
			else
			{
				OutColor = FLinearColor::MakeFromHSV8(RandomStream.FRandRange(0.f, 360.f), 180.f, 140.f);
			}
		}

		SetValue(Context, OutColor, &LinearColor);
		SetValue(Context, OutColor.ToFColor(true), &Color);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FMakeLiteralColorHSLDataflowNode::FMakeLiteralColorHSLDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Hue);
	RegisterInputConnection(&Saturation);
	RegisterInputConnection(&Lightness);

	RegisterOutputConnection(&LinearColor);
	RegisterOutputConnection(&Color);
}

void FMakeLiteralColorHSLDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&LinearColor) ||
		Out->IsA(&Color))
	{
		const float InHue = GetValue(Context, &Hue);
		const float InSaturation = GetValue(Context, &Saturation);
		const float InLightness = GetValue(Context, &Lightness);

		FLinearColor OutColor = UE::Dataflow::Color::ConvertHSLToRGB(InHue, InSaturation, InLightness);

		SetValue(Context, OutColor, &LinearColor);
		SetValue(Context, OutColor.ToFColor(false), &Color);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FMakeColorPaletteDataflowNode::FMakeColorPaletteDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterOutputConnection(&ColorPalette);
}

void FMakeColorPaletteDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&ColorPalette))
	{
		TArray<FLinearColor> OutColors;

		OutColors.Append(Color);

		SetValue(Context, MoveTemp(OutColors), &ColorPalette);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FColorToFColorDataflowNode::FColorToFColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&LinearColor);
	RegisterOutputConnection(&Color);
}

void FColorToFColorDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Color))
	{
		const FLinearColor InLinearColor = GetValue(Context, &LinearColor);;

		SetValue(Context, InLinearColor.ToFColor(true), &Color);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FFColorToColorDataflowNode::FFColorToColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Color);
	RegisterOutputConnection(&LinearColor);
}

void FFColorToColorDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&LinearColor))
	{
		const FColor InColor = GetValue(Context, &Color);;

		SetValue(Context, FLinearColor(InColor), &LinearColor);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FGetColorFromPaletteDataflowNode::FGetColorFromPaletteDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&ColorPalette);
	RegisterInputConnection(&Index);
	RegisterOutputConnection(&LinearColor);
}

void FGetColorFromPaletteDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&LinearColor))
	{
		const TArray<FLinearColor> InColorPalette = GetValue(Context, &ColorPalette);;
		const int32 InIndex = GetValue(Context, &Index);;

		if (InColorPalette.IsValidIndex(InIndex))
		{
			SetValue(Context, InColorPalette[InIndex], &LinearColor);
			return;
		}

		SetValue(Context, FLinearColor(), &LinearColor);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FMakeRandomColorPaletteHSLDataflowNode::FMakeRandomColorPaletteHSLDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&NumColors);
	RegisterInputConnection(&RandomSeed);
	RegisterInputConnection(&HueRandomMin);
	RegisterInputConnection(&HueRandomMax);
	RegisterInputConnection(&SaturationRandomMin);
	RegisterInputConnection(&SaturationRandomMax);
	RegisterInputConnection(&LightnessRandomMin);
	RegisterInputConnection(&LightnessRandomMax);
	RegisterInputConnection(&Tolerance);

	RegisterOutputConnection(&ColorPalette);
}

void FMakeRandomColorPaletteHSLDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&ColorPalette))
	{
		TArray<FLinearColor> OutColors;

		const int32 InNumColors = GetValue(Context, &NumColors);
		const int32 InRandomSeed = GetValue(Context, &RandomSeed);
		const float InHueRandomMin = GetValue(Context, &HueRandomMin);
		const float InHueRandomMax = GetValue(Context, &HueRandomMax);
		const float InSaturationRandomMin = GetValue(Context, &SaturationRandomMin);
		const float InSaturationRandomMax = GetValue(Context, &SaturationRandomMax);
		const float InLightnessRandomMin = GetValue(Context, &LightnessRandomMin);
		const float InLightnessRandomMax = GetValue(Context, &LightnessRandomMax);

		FRandomStream RandomStream;

		if (bDeterministic)
		{
			RandomStream.Initialize(InRandomSeed);
		}
		else
		{
			RandomStream.GenerateNewSeed();
		}

		OutColors.Reserve(InNumColors);
		for (int Idx = 0; Idx < InNumColors; ++Idx)
		{
			FVector HSL;
			if (bUsePseudoRandom)
			{
				HSL = UE::Dataflow::Color::MakePseudoRandomColorHSL(InRandomSeed + Idx * 7, InHueRandomMin, InHueRandomMax, InSaturationRandomMin, InSaturationRandomMax, InLightnessRandomMin, InLightnessRandomMax);
			}
			else
			{
				HSL = UE::Dataflow::Color::MakeRandomColorHSL(RandomStream, InHueRandomMin, InHueRandomMax, InSaturationRandomMin, InSaturationRandomMax, InLightnessRandomMin, InLightnessRandomMax);
			}

			FLinearColor Color = UE::Dataflow::Color::ConvertHSLToRGB(HSL.X, HSL.Y, HSL.Z);

			if (bFilter)
			{
				const double InTolerance = GetValue(Context, &Tolerance);
				if (!UE::Dataflow::Color::CheckIfColorUnique(OutColors, Color, InTolerance))
				{
					continue;
				}
			}

			OutColors.Add(Color);
		}

		SetValue(Context, MoveTemp(OutColors), &ColorPalette);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FMakeColorPaletteFromTextureDataflowNode::FMakeColorPaletteFromTextureDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Texture);
	RegisterInputConnection(&Tolerance);

	RegisterOutputConnection(&ColorPalette);
}

void FMakeColorPaletteFromTextureDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&ColorPalette))
	{
		TArray<FLinearColor> OutColors;

		const TObjectPtr<UTexture2D> InTexture = GetValue(Context, &Texture);
		const double InTolerance = GetValue(Context, &Tolerance);

		if (InTexture)
		{
			FImage Image;
			const bool bGotImage = UE::Dataflow::Image::GetImageFromTexture2D(*InTexture, Image);
			if (bGotImage && Image.SizeX > 0 && Image.SizeY > 0)
			{
				TArrayView64<FLinearColor> Pixels = Image.AsRGBA32F();
				TArray<FLinearColor> ColorArr(Pixels.GetData(), Pixels.Num());

				UE::Dataflow::Color::FilterColorArrayByTolerance(ColorArr, OutColors, InTolerance);
			}
		}

		SetValue(Context, MoveTemp(OutColors), &ColorPalette);
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FSetVertexColorOnMeshDataflowNode::FSetVertexColorOnMeshDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Mesh);
	RegisterInputConnection(&VertexSelection);
	RegisterInputConnection(&Color);
	RegisterInputConnection(&Index);
	RegisterInputConnection(&ColorPalette);

	RegisterOutputConnection(&Mesh, &Mesh);
}

void FSetVertexColorOnMeshDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Mesh))
	{
		if (TObjectPtr<UDataflowMesh> InMesh = GetValue(Context, &Mesh))
		{
			FDynamicMesh3 DynMesh(InMesh->GetDynamicMeshRef());

			int32 NumVertices = UE::Dataflow::Mesh::GetNumMeshVertices(&DynMesh);

			FDataflowVertexSelection InVertexSelection;
			InVertexSelection.Initialize(NumVertices, true);

			if (IsConnected(&VertexSelection))
			{
				InVertexSelection = GetValue(Context, &VertexSelection);
			}

			FLinearColor VertexColor = GetValue(Context, &Color);

			if (IsConnected(&ColorPalette))
			{
				const int32 InIndex = GetValue(Context, &Index);
				const TArray<FLinearColor> InColorPalette = GetValue(Context, &ColorPalette);

				if (InColorPalette.IsValidIndex(InIndex))
				{
					VertexColor = InColorPalette[InIndex];
				}
			}

			UE::Dataflow::Mesh::SetVertexColorOnMesh(DynMesh, InVertexSelection, VertexColor);

			TObjectPtr<UDataflowMesh> OutMesh = NewObject<UDataflowMesh>();
			OutMesh->SetDynamicMesh(DynMesh);

			SetValue(Context, OutMesh, &Mesh);
		}
	}
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FGetMeanColorDataflowNode::FGetMeanColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&ColorPalette);

	RegisterOutputConnection(&MeanColor);
}

void FGetMeanColorDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	FLinearColor OutMeanColor = FLinearColor::Black;

	if (Out->IsA(&MeanColor))
	{
		const TArray<FLinearColor>& InColorPalette = GetValue(Context, &ColorPalette);
		OutMeanColor = UE::Dataflow::Color::GetMeanColor(InColorPalette);
		SetValue(Context, OutMeanColor, &MeanColor);
		return;
	}

	SetValue(Context, OutMeanColor, &MeanColor);
}

/* ----------------------------------------------------------------------------------------------------------------------- */

FGetMedianColorDataflowNode::FGetMedianColorDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&ColorPalette);

	RegisterOutputConnection(&MedianColor);
}

void FGetMedianColorDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	FLinearColor OutMedianColor = FLinearColor::Black;

	if (Out->IsA(&MedianColor))
	{
		TArray<FLinearColor> InColorPalette = GetValue(Context, &ColorPalette);
		OutMedianColor = UE::Dataflow::Color::GetMedianColor(InColorPalette);
		SetValue(Context, OutMedianColor, &MedianColor);
		return;
	}

	SetValue(Context, OutMedianColor, &MedianColor);
}

/* ----------------------------------------------------------------------------------------------------------------------- */


FMakeRandomColorPaletteFromReferenceColorHSLDataflowNode::FMakeRandomColorPaletteFromReferenceColorHSLDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&ReferenceColor);
	RegisterInputConnection(&NumColors);
	RegisterInputConnection(&RandomSeed);
	RegisterInputConnection(&HueRandomRange);
	RegisterInputConnection(&SaturationRandomRange);
	RegisterInputConnection(&LightnessRandomRange);
	RegisterInputConnection(&Tolerance);

	RegisterOutputConnection(&ColorPalette);
}

void FMakeRandomColorPaletteFromReferenceColorHSLDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&ColorPalette))
	{
		TArray<FLinearColor> OutColors;

		const FLinearColor InReferenceColor = GetValue(Context, &ReferenceColor);
		const int32 InNumColors = GetValue(Context, &NumColors);
		const int32 InRandomSeed = GetValue(Context, &RandomSeed);
		FVector2D InHueRandomRange = GetValue(Context, &HueRandomRange);
		FVector2D InSaturationRandomRange = GetValue(Context, &SaturationRandomRange);
		FVector2D InLightnessRandomRange = GetValue(Context, &LightnessRandomRange);

		InHueRandomRange.X = FMath::Min(0.0, InHueRandomRange.X);
		InSaturationRandomRange.X = FMath::Min(0.0, InSaturationRandomRange.X);
		InLightnessRandomRange.X = FMath::Min(0.0, InLightnessRandomRange.X);

		FRandomStream RandomStream;

		if (bDeterministic)
		{
			RandomStream.Initialize(InRandomSeed);
		}
		else
		{
			RandomStream.GenerateNewSeed();
		}

		OutColors.Reserve(InNumColors);
		for (int Idx = 0; Idx < InNumColors; ++Idx)
		{
			FVector HSL = UE::Dataflow::Color::ConvertRGBToHSL(InReferenceColor.R, InReferenceColor.G, InReferenceColor.B);

			double HueRandomMin = FMath::Clamp(HSL.X + InHueRandomRange.X, 0.0, 360.0);
			double HueRandomMax = FMath::Clamp(HSL.X + InHueRandomRange.Y, 0.0, 360.0);
			double SaturationRandomMin = FMath::Clamp(HSL.Y + InSaturationRandomRange.X, 0.0, 100.0);
			double SaturationRandomMax = FMath::Clamp(HSL.Y + InSaturationRandomRange.Y, 0.0, 100.0);
			double LightnessRandomMin = FMath::Clamp(HSL.Z + InLightnessRandomRange.X, 0.0, 100.0);
			double LightnessRandomMax = FMath::Clamp(HSL.Z + InLightnessRandomRange.Y, 0.0, 100.0);

			if (bUsePseudoRandom)
			{
				HSL = UE::Dataflow::Color::MakePseudoRandomColorHSL(InRandomSeed + Idx * 7, HueRandomMin, HueRandomMax, SaturationRandomMin, SaturationRandomMax, LightnessRandomMin, LightnessRandomMax);
			}
			else
			{
				HSL = UE::Dataflow::Color::MakeRandomColorHSL(RandomStream, HueRandomMin, HueRandomMax, SaturationRandomMin, SaturationRandomMax, LightnessRandomMin, LightnessRandomMax);
			}

			FLinearColor Color = UE::Dataflow::Color::ConvertHSLToRGB(HSL.X, HSL.Y, HSL.Z);

			if (bFilter)
			{
				const double InTolerance = GetValue(Context, &Tolerance);
				if (!UE::Dataflow::Color::CheckIfColorUnique(OutColors, Color, InTolerance))
				{
					continue;
				}
			}

			OutColors.Add(Color);
		}

		SetValue(Context, MoveTemp(OutColors), &ColorPalette);
	}
}




#undef LOCTEXT_NAMESPACE
