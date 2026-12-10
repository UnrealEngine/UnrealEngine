// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/PerPlatformProperties.h"
#include "VariableFrameStrippingSettings.generated.h"

#if WITH_EDITORONLY_DATA
namespace UE::Anim::Compression { struct FAnimDDCKeyArgs; }
#endif

/**
 * Per-attribute key reduction applied to an animation sequence when it is cooked.
 * Mirrors the bone track settings on the owning UVariableFrameStrippingSettings.
 */
USTRUCT()
struct FAttributeFrameStrippingSettings
{
	GENERATED_BODY()

	/**
	 * Enables key reduction for the matched attribute.
	 * Defaults to false, so a project that does not configure this sees no change.
	 */
	UPROPERTY(Category = Compression, EditAnywhere)
	FPerPlatformBool UseVariableFrameStripping = FPerPlatformBool(false);

	/** The number of keys that are reduced to one. A rate of 1 strips nothing. */
	UPROPERTY(Category = Compression, EditAnywhere, meta = (ClampMin = "2"))
	FPerPlatformInt FrameStrippingRate = FPerPlatformInt(3);

	/**
	 * Allows reduction of an attribute type that steps rather than interpolates.
	 * Off by default. Reduction quantizes a stepped attribute to the reduced key grid, which
	 * can remove a short-lived state completely.
	 */
	UPROPERTY(Category = Compression, EditAnywhere)
	bool bAllowSteppedAttributes = false;
};

/*
* This is a wrapper for the Variable frame stripping Codec.
* It allows for the mass changing of settings on animation sequences in an editor accessible way.
*/
UCLASS(hidecategories = Object, MinimalAPI)
class UVariableFrameStrippingSettings : public UObject
{
	GENERATED_UCLASS_BODY()

	/**
	* Enables the change from standard 1/2 frame stripping to stripping a higher amount of frames per frame kept
	*/
	UPROPERTY(Category = Compression, EditAnywhere)
	FPerPlatformBool UseVariableFrameStripping;

	/**
	* The number of Frames that are stripped down to one.
	* Allows for overrides of that multiplier.
	* FrameStrippingRate == 1 would strip no frames, Therefore this is clamped to 2.
	*/
	UPROPERTY(Category = Compression, EditAnywhere, meta = (ClampMin = "2"))
	FPerPlatformInt FrameStrippingRate;

	/** Key reduction applied to attributes with no entry in PerAttributeFrameStripping. */
	UPROPERTY(Category = Compression, EditAnywhere)
	FAttributeFrameStrippingSettings DefaultAttributeFrameStripping;

	/** Per-attribute-name overrides, matched against FAnimationAttributeIdentifier::GetName(). */
	UPROPERTY(Category = Compression, EditAnywhere)
	TMap<FName, FAttributeFrameStrippingSettings> PerAttributeFrameStripping;

	/**
	 * Returns the settings that apply to InAttributeName, or nullptr when the attribute must
	 * never be reduced. Timecode attributes always return nullptr: they carry per-frame identity
	 * and reducing them corrupts the timecode.
	 */
	ENGINE_API const FAttributeFrameStrippingSettings* ResolveAttributeSettings(FName InAttributeName) const;

#if WITH_EDITORONLY_DATA
	/** Generates a DDC key that takes into account the current settings, selected codec, input anim sequence and TargetPlatform */
	ENGINE_API void PopulateDDCKey(const UE::Anim::Compression::FAnimDDCKeyArgs& KeyArgs, FArchive& Ar);

#endif
};
