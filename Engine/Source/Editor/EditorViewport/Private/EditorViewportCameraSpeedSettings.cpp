// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorViewportCameraSpeedSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorViewportCameraSpeedSettings)

namespace UE::Editor::Private
{
	constexpr float SMALLEST_SPEED = 0.0001f;
}

FEditorViewportCameraSpeedSettings::FEditorViewportCameraSpeedSettings(float Speed)
{
	if (Speed < UE::Editor::Private::SMALLEST_SPEED)
	{
		return;
	}
	
	if (Speed < AbsoluteMinSpeed)
	{
		AbsoluteMinSpeed = Speed;
	}
	if (Speed > AbsoluteMaxSpeed)
	{
		AbsoluteMaxSpeed = Speed;
	}
	
	CurrentSpeed = Speed;
}

FEditorViewportCameraSpeedSettings::FEditorViewportCameraSpeedSettings(float Speed, float Min, float Max)
{
	SetAbsoluteSpeedRange(Min, Max);
	SetCurrentSpeed(Speed);
}

FEditorViewportCameraSpeedSettings FEditorViewportCameraSpeedSettings::FromUIRange(float Speed, float UIMin, float UIMax)
{
	FEditorViewportCameraSpeedSettings NewSettings(Speed);
	
	NewSettings.SetAbsoluteSpeedRange(
		FMath::Min(NewSettings.AbsoluteMinSpeed, UIMin),
		FMath::Max(NewSettings.AbsoluteMaxSpeed, UIMax)
	);
	
	NewSettings.SetUISpeedRange(UIMin, UIMax);
	
	return NewSettings;
}

float FEditorViewportCameraSpeedSettings::GetCurrentSpeed() const
{
	return CurrentSpeed;
}

void FEditorViewportCameraSpeedSettings::SetCurrentSpeed(float NewSpeed)
{
	CurrentSpeed = FMath::Clamp(NewSpeed, AbsoluteMinSpeed, AbsoluteMaxSpeed);
}

float FEditorViewportCameraSpeedSettings::GetAbsoluteMinSpeed() const
{
	return AbsoluteMinSpeed;
}

float FEditorViewportCameraSpeedSettings::GetMinUISpeed() const
{
	return MinUISpeed;
}

float FEditorViewportCameraSpeedSettings::GetAbsoluteMaxSpeed() const
{
	return AbsoluteMaxSpeed;
}

float FEditorViewportCameraSpeedSettings::GetMaxUISpeed() const
{
	return MaxUISpeed;
}

void FEditorViewportCameraSpeedSettings::SetAbsoluteSpeedRange(float NewMinSpeed, float NewMaxSpeed)
{
	AbsoluteMinSpeed = FMath::Max(NewMinSpeed, UE::Editor::Private::SMALLEST_SPEED);
	AbsoluteMaxSpeed = FMath::Max(NewMaxSpeed, AbsoluteMinSpeed);

	// Compare the clamped values, not the raw parameters: two distinct below-minimum inputs clamp to
	// the same speed and must still be separated to keep the range non-degenerate.
	if (AbsoluteMinSpeed == AbsoluteMaxSpeed)
	{
		AbsoluteMaxSpeed = AbsoluteMinSpeed + 1.0f;
	}
	
	SetUISpeedRange(MinUISpeed, MaxUISpeed);
	SetCurrentSpeed(CurrentSpeed);
}

void FEditorViewportCameraSpeedSettings::SetUISpeedRange(float NewMinSpeed, float NewMaxSpeed)
{
	if (NewMinSpeed > NewMaxSpeed)
	{
		const float Swap = NewMaxSpeed;
		NewMaxSpeed = NewMinSpeed;
		NewMinSpeed = Swap; 
	}

	MinUISpeed = FMath::Max(AbsoluteMinSpeed, FMath::Min(NewMinSpeed, AbsoluteMaxSpeed));
	MaxUISpeed = FMath::Min(AbsoluteMaxSpeed, FMath::Max(NewMaxSpeed, AbsoluteMinSpeed));
	
	if (MinUISpeed == MaxUISpeed)
	{
		if (MinUISpeed >= AbsoluteMaxSpeed - 1.0f)
		{
			MinUISpeed = FMath::Max(AbsoluteMinSpeed, AbsoluteMaxSpeed - 1.0f);
		}
		else
		{
			MaxUISpeed = FMath::Min(AbsoluteMaxSpeed, MinUISpeed + 1.0f);
		}
	}
}

float FEditorViewportCameraSpeedSettings::GetRelativeSpeed() const
{
	const float Range = AbsoluteMaxSpeed - AbsoluteMinSpeed;
	return Range > 0.0f ? (CurrentSpeed - AbsoluteMinSpeed) / Range : 0.0f;
}

void FEditorViewportCameraSpeedSettings::SetRelativeSpeed(float RelativeSpeed)
{
	CurrentSpeed = FMath::Lerp(AbsoluteMinSpeed, AbsoluteMaxSpeed, RelativeSpeed);
}

float FEditorViewportCameraSpeedSettings::GetRelativeUISpeed() const
{
	const float Range = MaxUISpeed - MinUISpeed;
	return Range > 0.0f ? (CurrentSpeed - MinUISpeed) / Range : 0.0f;
}

void FEditorViewportCameraSpeedSettings::SetRelativeUISpeed(float RelativeUISpeed)
{
	CurrentSpeed = FMath::Lerp(MinUISpeed, MaxUISpeed, RelativeUISpeed);
}

float FEditorViewportCameraSpeedSettings::GetLowSpeedWarningThreshold() const
{
	return LowSpeedWarningThreshold;
}
