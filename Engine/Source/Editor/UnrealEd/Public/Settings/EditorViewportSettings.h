// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorViewportSettings.generated.h"

USTRUCT(MinimalAPI)
struct FEditorViewportCameraSpeedSettings
{
	GENERATED_BODY()
	
	UNREALED_API FEditorViewportCameraSpeedSettings() {}
	UNREALED_API FEditorViewportCameraSpeedSettings(float Speed);
	UNREALED_API FEditorViewportCameraSpeedSettings(float Speed, float Min, float Max);
	
	
public:
	UNREALED_API float GetCurrentSpeed() const;
	UNREALED_API void SetCurrentSpeed(float NewSpeed);
	
	UNREALED_API float GetMinSpeed() const;
	UNREALED_API void SetMinSpeed(float NewMinSpeed);
	
	UNREALED_API float GetMaxSpeed() const;
	UNREALED_API void SetMaxSpeed(float NewMaxSpeed);
	
	/** Get the camera speed relative to the min & max, ranging from 0..1 */
	UNREALED_API float GetRelativeSpeed() const;
	
	/** Set the camera speed with a 0..1 value relative to the min & max */
	UNREALED_API void SetRelativeSpeed(float RelativeSpeed);
	
private:
	/** The speed of the camera */
	UPROPERTY(EditAnywhere, Category = Camera, Meta = (ClampMin = 0.001f))
	float CurrentSpeed = 1.0f;
	
	/** The minimum speed of the camera */
	UPROPERTY(EditAnywhere, Category = Camera, Meta = (ClampMin = 0.001f))
	float MinSpeed = 0.033f;
	
	/** The maximum speed of the camera */
	UPROPERTY(EditAnywhere, Category = Camera, Meta = (ClampMin = 1.0f))
	float MaxSpeed = 32.0f;
	
};
