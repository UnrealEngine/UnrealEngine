// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	UCurveLinearColorAtlas.cpp
=============================================================================*/

#include "Curves/CurveLinearColorAtlas.h"
#include "Curves/CurveLinearColor.h"

#if WITH_EDITORONLY_DATA
#include "Curves/CurveAtlasEditorData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CurveLinearColorAtlas)


UCurveLinearColorAtlas::UCurveLinearColorAtlas(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// a better default value for TextureSize is 32 or 64
	//	but that's not simple to change because of the way UProps serialize deltas
	//	instead we change the value in UCurveLinearColorAtlasFactory
	TextureSize = 256;

	Filter = TextureFilter::TF_Bilinear;
	SRGB = false;
	AddressX = TA_Clamp;
	AddressY = TA_Clamp;
	CompressionSettings = TC_HDR;
}

#if WITH_EDITOR
bool UCurveLinearColorAtlas::CanEditChange(const FProperty* InProperty) const
{
	return Super::CanEditChange(InProperty) && GetPartial<FCurveAtlasEditorData>().CanEditChange(InProperty);
}

void UCurveLinearColorAtlas::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	GetPartial<FCurveAtlasEditorData>().PostEditChangeProperty(PropertyChangedEvent);
}
#endif

void UCurveLinearColorAtlas::PostLoad()
{
#if WITH_EDITOR
	GetPartial<FCurveAtlasEditorData>().BindCurvesAndUpdateTextures();
#endif

	// Super is UTexture2D
	//	will do CachePlatformData for us

	Super::PostLoad();
}

#if WITH_EDITORONLY_DATA
FGuid UCurveLinearColorAtlas::BuildLightingGuid()
{
	return BuildLightingGuidFromHash();
}
#endif // WITH_EDITORONLY_DATA

bool UCurveLinearColorAtlas::GetCurveIndex(UCurveLinearColor* InCurve, int32& Index)
{
	Index = GradientCurves.Find(InCurve);
	if (Index != INDEX_NONE)
	{
		return true;
	}
	return false;
}

bool UCurveLinearColorAtlas::GetCurvePosition(UCurveLinearColor* InCurve, float& Position)
{
	int32 Index = GradientCurves.Find(InCurve);
	Position = 0.0f;
	if (Index != INDEX_NONE)
	{
		Position = (float)Index;
		return true;
	}
	return false;
}

