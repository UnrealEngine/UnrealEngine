// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "Misc/Guid.h"
#include "RenderResource.h"
#include "Curves/CurveLinearColor.h"
#include "ToonProfile.generated.h"

#define MAX_TOON_PROFILE_COUNT 256

class UTexture;
class UTexture2D;
class FRDGBuilder;
class FTextureReference;



// Struct with all the settings we want in UToonProfile, separate to make it easer to pass this data around in the engine.
USTRUCT(BlueprintType)
struct FToonProfileStruct
{
	GENERATED_USTRUCT_BODY()

	/**
	* Define the diffuse ramp.
	*/
	UPROPERTY(Category = "Diffuse", EditAnywhere, meta = (AllowZoomOutput = "false", ShowZoomButtons = "false", ViewMinInput = "0", ViewMaxInput = "1", ViewMinOutput = "0", ViewMaxOutput = "1", TimelineLength = "1", ShowInputGridNumbers="false", ShowOutputGridNumbers="false"))
	FRuntimeCurveLinearColor DiffuseRamp;

	/**
	 * The diffuse texture dithering pattern. It is recommended for it to be grey scale level in [0, 1], internally remapped to [-1, 1] for positive and negative offset.
	 */
	UPROPERTY(Category = "Diffuse", EditAnywhere)
	TObjectPtr<UTexture> DiffuseDitherPattern;

	/**
	 * The strength of the offset applied by the dither pattern to the diffuse ramp.
	 */
	UPROPERTY(Category = "Diffuse", EditAnywhere, meta = (UIMin = 0.0, UIMax = 1.0, ClampMin = 0.0))
	float DiffuseDitherPatternStrength;

	/**
	 * The size on screen of the dithering pattern.
	 */
	UPROPERTY(Category = "Diffuse", EditAnywhere, meta = (UIMin = 0.0, UIMax = 1.0, ClampMin = 0.0))
	float DiffuseDitherPatternSize;

	/**
	* Define the specular ramp.
	*/
	UPROPERTY(Category = "Specular", EditAnywhere, meta = (AllowZoomOutput = "false", ShowZoomButtons = "false", ViewMinInput = "0", ViewMaxInput = "1", ViewMinOutput = "0", ViewMaxOutput = "1", TimelineLength = "1", ShowInputGridNumbers="false", ShowOutputGridNumbers="false"))
	FRuntimeCurveLinearColor SpecularRamp;

	/**
	 * The specular texture dithering pattern. It is recommended for it to be grey scale level in [0, 1], internally remapped to [-1, 1] for positive and negative offset.
	 */
	UPROPERTY(Category = "Specular", EditAnywhere)
	TObjectPtr<UTexture> SpecularDitherPattern;

	/**
	 * The strength of the offset applied by the dither pattern to the specular ramp.
	 */
	UPROPERTY(Category = "Specular", EditAnywhere, meta = (UIMin = 0.0, UIMax = 1.0, ClampMin = 0.0))
	float SpecularDitherPatternStrength;

	/**
	 * The size on screen of the dithering pattern.
	 */
	UPROPERTY(Category = "Specular", EditAnywhere, meta = (UIMin = 0.0, UIMax = 1.0, ClampMin = 0.0))
	float SpecularDitherPatternSize;

	FToonProfileStruct();

	void Invalidate()
	{
		*this = FToonProfileStruct();
	}
};

/**
 * Toon profile asset, can be specified at a material. 
 * Don't change at runtime. All properties in here are per material.
 */
UCLASS(autoexpandcategories = ToonProfile, MinimalAPI)
class UToonProfile : public UObject
{
	GENERATED_UCLASS_BODY()

	UPROPERTY(Category = UToonProfile, EditAnywhere, meta = (ShowOnlyInnerProperties))
	struct FToonProfileStruct Settings;

	UPROPERTY()
	FGuid Guid;

	//~ Begin UObject Interface
	virtual void BeginDestroy();
	virtual void PostDuplicate(EDuplicateMode::Type DuplicateMode);
#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent);
#endif
	//~ End UObject Interface
};

namespace ToonProfile
{
// Atlas - Initializes or updates the contents of the toon profile texture.
ENGINE_API void UpdateToonProfileTextureAtlas(FRDGBuilder& GraphBuilder, EShaderPlatform ShaderPlatform);

// Atlas - Returns the toon profile texture if it exists, or null.
ENGINE_API FRHITexture* GetToonProfileTextureAtlas();

// Atlas - Returns the toon profile texture if it exists, or black.
ENGINE_API FRHITexture* GetToonProfileTextureAtlasWithFallback();

// Profile - Initializes or updates the contents of the toon profile texture.
ENGINE_API int32 AddOrUpdateProfile(const UToonProfile* InProfile, const FGuid& InGuid, const FToonProfileStruct InSettings);

// Profile - Returns the toon profile ID shader parameter name
ENGINE_API FName GetToonProfileParameterName(const UToonProfile* InProfile);

// Profile - Returns the toon profile ID for a given toon Profile object in [0, 255]
ENGINE_API float GetToonProfileId(const UToonProfile* In);

// Profile - Returns the shader parameter name for a toon profile.
ENGINE_API FName CreateToonProfileParameterName(UToonProfile* InProfile);
}