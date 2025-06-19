// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/EnumRange.h"

#include "MetaHumanCharacterViewport.generated.h"

UENUM()
enum class EMetaHumanCharacterEnvironment : uint8
{
	Studio,
	Split,
	Fireside,
	Moonlight,
	Tungsten,
	Portrait,
	RedLantern,
	TextureBooth,

	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterEnvironment, EMetaHumanCharacterEnvironment::Count);

UENUM()
enum class EMetaHumanCharacterLOD : uint8
{
	LOD0,
	LOD1,
	LOD2,
	LOD3,
	LOD4,
	LOD5,
	LOD6,
	LOD7,
	Auto,
	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterLOD, EMetaHumanCharacterLOD::Count);

UENUM()
enum class EMetaHumanCharacterCameraFrame : uint8
{
	Auto,
	Face,
	Body,
	Far,
	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterCameraFrame, EMetaHumanCharacterCameraFrame::Count);

UENUM()
enum class EMetaHumanCharacterRenderingQuality : uint8
{
	Medium,
	High,
	Epic,
	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterRenderingQuality, EMetaHumanCharacterRenderingQuality::Count);


USTRUCT()
struct FMetaHumanCharacterViewportSettings
{
	GENERATED_BODY()
	
public:

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	EMetaHumanCharacterEnvironment CharacterEnvironment = EMetaHumanCharacterEnvironment::Studio;

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	FLinearColor BackgroundColor = FLinearColor::White;

	UPROPERTY(VisibleAnywhere, Category = "Viewport", meta = (UIMin = "-270", UIMax = "270", ClampMin = "-270", ClampMax = "270"))
	float LightRotation = 0.0f;

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	bool bTonemapperEnabled = true;

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	EMetaHumanCharacterLOD LevelOfDetail = EMetaHumanCharacterLOD::LOD0;

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	EMetaHumanCharacterCameraFrame CameraFrame = EMetaHumanCharacterCameraFrame::Auto;

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	EMetaHumanCharacterRenderingQuality RenderingQuality = EMetaHumanCharacterRenderingQuality::Epic;

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	bool bAlwaysUseHairCards = false;

	UPROPERTY(VisibleAnywhere, Category = "Viewport")
	bool bShowViewportOverlays = true;
};