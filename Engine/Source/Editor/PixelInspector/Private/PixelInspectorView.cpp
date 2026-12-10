// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PixelInspectorView.h"

#include "Containers/Array.h"
#include "PixelInspectorSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PixelInspectorView)


UPixelInspectorView::UPixelInspectorView(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	for (int i = 0; i < FinalColorContextGridSize*FinalColorContextGridSize; ++i)
	{
		FinalColorContext[i] = FLinearColor::Green;
	}
	FinalColor = FLinearColor::Green;
	PreExposure = 1.f;
	SceneColorBeforePostProcessing = FLinearColor::Green;
	SceneColorBeforeTonemap = FLinearColor::Black;
	LuminanceBeforeTonemap = 0.0f;
	Normal = FVector(0.0f);
	PerObjectGBufferData = 0.0f;
	Metallic = 0.0f;
	Specular = 0.0f;
	Roughness = 0.0f;
	MaterialShadingModel = EMaterialShadingModel::MSM_DefaultLit;
	SelectiveOutputMask = 0;
	BaseColor = FLinearColor::Black;
	IndirectIrradiance = 0.0f;
	AmbientOcclusion = 0.0f;

	//Custom Data
	SubSurfaceColor = FLinearColor::Black;
	SubsurfaceProfile = FVector(0.0f);
	Opacity = 0.0f;
	ClearCoat = 0.0f;
	ClearCoatRoughness = 0.0f;
	WorldNormal = FVector(0.0f);
	BackLit = 0.0f;
	Cloth = 0.0f;
	EyeTangent = FVector(0.0f);
	IrisMask = 0.0f;
	IrisDistance = 0.0f;
}

void UPixelInspectorView::SetFromSample(const FPixelInspectorSample& Result)
{
	Substrate = Result.Substrate;
	SampleViewportId = Result.ViewportId;
	SampleViewportSize = Result.ViewportSize;
	SampleCoordinate = Result.Coordinate;
	SampleViewRect = Result.ViewRect;
	FinalColorViewSize = Result.FinalColorViewSize;
	ContextValid = Result.FinalColorContextValid;
	bGBufferValid = Result.bGBufferValid;
	bCustomDataValid = Result.bCustomDataValid;
	FinalColor = FLinearColor::Green;
	// Preserve the decoded context and use the existing sentinel for unavailable cells.
	for (int i = 0; i < FinalColorContextGridSize*FinalColorContextGridSize; ++i)
	{
		if (Result.FinalColorContext.IsValidIndex(i) && Result.FinalColorContextValid.IsValidIndex(i) && Result.FinalColorContextValid[i])
		{
			FinalColorContext[i] = Result.FinalColorContext[i];
			if (i == FMath::FloorToInt((FinalColorContextGridSize*FinalColorContextGridSize)/2.0f))
			{
				FinalColor = Result.FinalColorContext[i];
			}
		}
		else
		{
			FinalColorContext[i] = FLinearColor::Green;
		}
	}
	
	PreExposure = Result.PreExposure;
	SceneColorBeforePostProcessing = Result.SceneColorBeforePostProcessing;
	SceneColorBeforeTonemap = Result.SceneColorBeforeTonemap;
	LuminanceBeforeTonemap = Result.LuminanceBeforeTonemap;
	Normal = Result.Normal;
	PerObjectGBufferData = Result.PerObjectGBufferData;
	Metallic = Result.Metallic;
	Specular = Result.Specular;
	Roughness = Result.Roughness;
	MaterialShadingModel = Result.MaterialShadingModel;
	SelectiveOutputMask = Result.SelectiveOutputMask;
	BaseColor = Result.BaseColor;
	IndirectIrradiance = Result.IndirectIrradiance;
	AmbientOcclusion = Result.AmbientOcclusion;

	//Custom Data
	SubSurfaceColor = Result.SubSurfaceColor;
	SubsurfaceProfile = Result.SubsurfaceProfile;
	Opacity = Result.Opacity;
	ClearCoat = Result.ClearCoat;
	ClearCoatRoughness = Result.ClearCoatRoughness;
	WorldNormal = Result.WorldNormal;
	BackLit = Result.BackLit;
	Cloth = Result.Cloth;
	EyeTangent = Result.EyeTangent;
	IrisMask = Result.IrisMask;
	IrisDistance = Result.IrisDistance;
}

bool UPixelInspectorView::GetContextCoordinate(int32 Row, int32 Column, FIntPoint& OutCoordinate) const
{
	if (Row < 0 || Column < 0 || Row >= FinalColorContextGridSize || Column >= FinalColorContextGridSize
		|| !ContextValid.IsValidIndex(Column + Row * FinalColorContextGridSize)
		|| !ContextValid[Column + Row * FinalColorContextGridSize]
		|| FinalColorViewSize.GetMin() <= 0 || SampleViewRect.Width() <= 0 || SampleViewRect.Height() <= 0)
	{
		return false;
	}
	const FIntPoint Offset(Column - FinalColorContextGridSize / 2, Row - FinalColorContextGridSize / 2);
	if (Offset == FIntPoint::ZeroValue)
	{
		OutCoordinate = SampleCoordinate;
		return true;
	}
	const FVector2D UV = (FVector2D(SampleCoordinate - SampleViewRect.Min) + FVector2D(0.5, 0.5)) / FVector2D(SampleViewRect.Size());
	const FIntPoint TexturePixel(FMath::FloorToInt(UV.X * FinalColorViewSize.X) + Offset.X,
		FMath::FloorToInt(UV.Y * FinalColorViewSize.Y) + Offset.Y);
	const FVector2D ViewportPixel = (FVector2D(TexturePixel) + FVector2D(0.5, 0.5))
		* FVector2D(SampleViewRect.Size()) / FVector2D(FinalColorViewSize);
	OutCoordinate = SampleViewRect.Min + FIntPoint(FMath::FloorToInt(ViewportPixel.X), FMath::FloorToInt(ViewportPixel.Y));
	if (!SampleViewRect.Contains(OutCoordinate))
	{
		return false;
	}
	// Supersampling can leave context texels unreachable through integer viewport coordinates.
	const FVector2D MappedUV = (FVector2D(OutCoordinate - SampleViewRect.Min) + FVector2D(0.5, 0.5)) / FVector2D(SampleViewRect.Size());
	const FIntPoint MappedTexturePixel(FMath::FloorToInt(MappedUV.X * FinalColorViewSize.X),
		FMath::FloorToInt(MappedUV.Y * FinalColorViewSize.Y));
	return MappedTexturePixel == TexturePixel;
}
