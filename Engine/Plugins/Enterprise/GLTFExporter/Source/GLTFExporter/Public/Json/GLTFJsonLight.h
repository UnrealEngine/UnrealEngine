// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Json/GLTFJsonCore.h"

struct GLTFEXPORTER_API FGLTFJsonSpotLight : IGLTFJsonObject
{
	float InnerConeAngle;
	float OuterConeAngle;

	FGLTFJsonSpotLight()
		: InnerConeAngle(0)
		, OuterConeAngle(HALF_PI)
	{
	}

	virtual void WriteObject(IGLTFJsonWriter& Writer) const override;
};

struct GLTFEXPORTER_API FGLTFJsonLight : IGLTFJsonIndexedObject
{
	FString Name;

	EGLTFJsonLightType Type;

	FGLTFJsonColor3 Color;

	float Intensity;
	float Range;

	FGLTFJsonSpotLight Spot;

	virtual void WriteObject(IGLTFJsonWriter& Writer) const override;

protected:

	friend TGLTFJsonIndexedObjectArray<FGLTFJsonLight, void>;

	FGLTFJsonLight(int32 Index)
		: IGLTFJsonIndexedObject(Index)
		, Type(EGLTFJsonLightType::None)
		, Color(FGLTFJsonColor3::White)
		, Intensity(1)
		, Range(0)
	{
	}
};


struct GLTFEXPORTER_API FGLTFJsonLightIES : IGLTFJsonIndexedObject
{
	FString Name;

	FString URI;

	FString MimeType;
	FGLTFJsonBufferView* BufferView;

	virtual void WriteObject(IGLTFJsonWriter& Writer) const override;

protected:

	friend TGLTFJsonIndexedObjectArray<FGLTFJsonLightIES, void>;

	FGLTFJsonLightIES(int32 Index)
		: IGLTFJsonIndexedObject(Index)
		, MimeType(TEXT("application/x-ies-lm-63"))
		, BufferView(nullptr)
	{
	}
};

struct GLTFEXPORTER_API FGLTFJsonLightIESInstance : IGLTFJsonIndexedObject
{
	//FGLTFJsonColor3 Color; //Note: While IES extension can store the Color, the Export will save out the Color within the KHR_Lights_Punctual extension.
	float Multiplier;

	virtual void WriteObject(IGLTFJsonWriter& Writer) const override;

	FGLTFJsonLightIES* LightIES;

	bool HasValue() { return LightIES && (LightIES->URI.Len() || LightIES->BufferView); }

protected:

	friend TGLTFJsonIndexedObjectArray<FGLTFJsonLightIESInstance, void>;

	FGLTFJsonLightIESInstance(int32 Index)
		: IGLTFJsonIndexedObject(Index)
		, Multiplier(1)
		, LightIES(nullptr)
	{
	}
};