// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/EditorViewportSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorViewportSettings)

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
	
	if (Speed < MinSpeed)
	{
		MinSpeed = Speed;
	}
	if (Speed > MaxSpeed)
	{
		MaxSpeed = Speed;
	}
	
	CurrentSpeed = Speed;
}

FEditorViewportCameraSpeedSettings::FEditorViewportCameraSpeedSettings(float Speed, float Min, float Max)
{
	SetMinSpeed(Min);
	SetMaxSpeed(Max);
	SetCurrentSpeed(Speed);
}

float FEditorViewportCameraSpeedSettings::GetCurrentSpeed() const
{
	return CurrentSpeed;
}

void FEditorViewportCameraSpeedSettings::SetCurrentSpeed(float NewSpeed)
{
	CurrentSpeed = FMath::Clamp(NewSpeed, MinSpeed, MaxSpeed);
}

float FEditorViewportCameraSpeedSettings::GetMinSpeed() const
{
	return MinSpeed;
}

void FEditorViewportCameraSpeedSettings::SetMinSpeed(float NewMinSpeed)
{
	if (NewMinSpeed < UE::Editor::Private::SMALLEST_SPEED)
	{
		return;
	}

	MinSpeed = NewMinSpeed;
	
	if (NewMinSpeed > MaxSpeed)
	{
		MaxSpeed = NewMinSpeed + 1.0f;
	}
	
	CurrentSpeed = FMath::Clamp(CurrentSpeed, MinSpeed, MaxSpeed);
}

float FEditorViewportCameraSpeedSettings::GetMaxSpeed() const
{
	return MaxSpeed;
}

void FEditorViewportCameraSpeedSettings::SetMaxSpeed(float NewMaxSpeed)
{
	if (NewMaxSpeed < UE::Editor::Private::SMALLEST_SPEED)
	{
		return;
	}

	if (NewMaxSpeed < MinSpeed)
	{
		MinSpeed = FMath::Max(NewMaxSpeed - 1.0f, UE::Editor::Private::SMALLEST_SPEED);
		MaxSpeed = FMath::Max(NewMaxSpeed, 0.002f);
	}
	else
	{
		MaxSpeed = NewMaxSpeed;
	}
	
	CurrentSpeed = FMath::Clamp(CurrentSpeed, MinSpeed, MaxSpeed);
}

float FEditorViewportCameraSpeedSettings::GetRelativeSpeed() const
{
	return (CurrentSpeed - MinSpeed) / (MaxSpeed - MinSpeed);
}

void FEditorViewportCameraSpeedSettings::SetRelativeSpeed(float RelativeSpeed)
{
	CurrentSpeed = FMath::Lerp(MinSpeed, MaxSpeed, RelativeSpeed);
}
