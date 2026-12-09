// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"

// CoreUObject
#include "UObject/NameTypes.h"

// Engine
#include "Engine/DataAsset.h"

#include "CharacterCameraConfig.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

/**
 * A single named camera framing: which focus target to frame (resolved by name via the focus-target provider)
 * plus the framing policy applied to that target's bounds. Authored as content in a UCharacterCameraConfig, so
 * the set of framings and their policies is data-driven rather than hard-coded. Multiple frames may share one
 * focus target with different policies (e.g. a "Body" and a "Far" frame that both frame the body mesh).
 */
USTRUCT(BlueprintType)
struct FCharacterCameraFrame
{
	GENERATED_BODY()

	/** Stable key used to select this frame (persisted in the camera state; shown in the framing menu). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FName Name;

	/** Display name shown for this frame in the framing picker. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FText DisplayName;

	/**
	 * Focus target this frame frames, resolved by name by the focus-target provider (e.g. the preview actor).
	 * If the provider doesn't recognize it, the tool falls back to the config's FallbackFocusTarget.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FName FocusTarget;

	/** Multiplies the focus bounds to set the framing distance (smaller = closer). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	float DistanceScale = 0.9f;

	/** Shifts the focus origin by this fraction of the bounds extent before framing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FVector Offset = FVector::ZeroVector;

	/**
	 * Orbit rotation applied when framing this frame. The viewport reads it as its orbit camera does
	 * (FViewportCameraTransform::ComputeOrbitMatrix), so it is not the rendered view rotation: a yaw of 180 looks along -Y.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FRotator Rotation = FRotator(0.0, 180.0, 0.0);
};

/** An ordered set of selectable camera framings for a character editor, authored as content. */
UCLASS(BlueprintType)
class UCharacterCameraConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	/** The selectable framings (ordered; the order drives the framing menu and frame cycling). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera", meta = (TitleProperty = "Name"))
	TArray<FCharacterCameraFrame> Frames;

	/** Frame shown when the character has no explicit selection yet (must match a frame's Name). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera", meta = (GetOptions = "GetFrameNames"))
	FName DefaultFrame;

	/**
	 * Focus-target name passed to the provider when a frame's FocusTarget isn't recognized. Should be a name the
	 * provider always resolves (e.g. the body), so framing still works when a frame references unknown geometry.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FName FallbackFocusTarget;

	/** Returns the frame whose Name matches InName, or nullptr if none. */
	UE_API const FCharacterCameraFrame* FindFrameByName(FName InName) const;

private:
	/** Editor combo-box source for DefaultFrame (frame Names, in order). */
	UFUNCTION()
	TArray<FName> GetFrameNames() const;
};

#undef UE_API