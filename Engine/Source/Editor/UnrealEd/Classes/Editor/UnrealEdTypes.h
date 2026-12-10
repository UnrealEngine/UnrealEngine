// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 *	This will hold all of our enums and types and such that we need to
 *	use in multiple files where the enum can't be mapped to a specific file.
 */

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
// ELevelViewportType was relocated to the EditorViewport module (LevelViewportType.h). This forward
// include keeps existing UnrealEdTypes.h includers compiling unchanged; a CoreRedirects EnumRedirect
// (/Script/UnrealEd.ELevelViewportType -> /Script/EditorViewport.ELevelViewportType) covers config.
#include "LevelViewportType.h"
#include "UnrealEdTypes.generated.h"

// Structures for 'optional' Lightmass parameters...

/** Base LightmassParameterValue class */
USTRUCT()
struct FLightmassParameterValue
{
	GENERATED_USTRUCT_BODY()

	/** If true, override the given parameter with the given settings */
	UPROPERTY(EditAnywhere, Category=LightmassParameterValue)
	uint32 bOverride:1;


	FLightmassParameterValue()
		: bOverride(false)
	{
	}

};

/** Boolean parameter value */
USTRUCT()
struct FLightmassBooleanParameterValue : public FLightmassParameterValue
{
	GENERATED_USTRUCT_BODY()

	/** The boolean value to override the parent value with */
	UPROPERTY(EditAnywhere, Category=LightmassBooleanParameterValue)
	uint32 ParameterValue:1;


	FLightmassBooleanParameterValue()
		: ParameterValue(false)
	{
	}

};

/** Scalar parameter value */
USTRUCT()
struct FLightmassScalarParameterValue : public FLightmassParameterValue
{
	GENERATED_USTRUCT_BODY()

	/** The scalar value to override the parent value with */
	UPROPERTY(EditAnywhere, Category=LightmassScalarParameterValue)
	float ParameterValue;



		FLightmassScalarParameterValue(): ParameterValue(0)
		{
		}
		FLightmassScalarParameterValue(float InParameterValue): ParameterValue(InParameterValue)
		{
		}
	
};

/** Structure for 'parameterized' Lightmass settings */
USTRUCT()
struct FLightmassParameterizedMaterialSettings
{
	GENERATED_USTRUCT_BODY()

	/** If true, forces translucency to cast static shadows as if the material were masked. */
	UPROPERTY(EditAnywhere, Category=LightmassParameterizedMaterialSettings)
	struct FLightmassBooleanParameterValue CastShadowAsMasked;

	/** Scales the emissive contribution of this material to static lighting. */
	UPROPERTY(EditAnywhere, Category=LightmassParameterizedMaterialSettings)
	struct FLightmassScalarParameterValue EmissiveBoost;

	/** Scales the diffuse contribution of this material to static lighting. */
	UPROPERTY(EditAnywhere, Category=LightmassParameterizedMaterialSettings)
	struct FLightmassScalarParameterValue DiffuseBoost;

	/** 
	 * Scales the resolution that this material's attributes were exported at. 
	 * This is useful for increasing material resolution when details are needed.
	 */
	UPROPERTY(EditAnywhere, Category=LightmassParameterizedMaterialSettings)
	struct FLightmassScalarParameterValue ExportResolutionScale;

	FLightmassParameterizedMaterialSettings()
		: EmissiveBoost(1.0f)
		, DiffuseBoost(1.0f)
		, ExportResolutionScale(1.0f)
	{}
};


UENUM()
enum EDestructiveAssetActions : int
{
	AssetDelete = 0,
	AssetRename = 1 << 0,
	AssetMove = 1 << 1,
	AssetPrivatize = 1 << 2
};

/** Simple Return struct for supplying success or failure with an optional error message */
struct FResultMessage
{
	bool bSuccess = false;
	FString ErrorMessage;
};

UCLASS(abstract, config=UnrealEd)
class UUnrealEdTypes : public UObject
{
	GENERATED_UCLASS_BODY()

};

