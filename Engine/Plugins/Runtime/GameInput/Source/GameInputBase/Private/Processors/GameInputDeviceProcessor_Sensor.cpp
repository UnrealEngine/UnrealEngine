// Copyright Epic Games, Inc. All Rights Reserved.

#include "Processors/GameInputDeviceProcessor_Sensor.h"

#include "GameInputDeveloperSettings.h"
#include "GameInputLogging.h"
#include "GameInputUtils.h"
#include "GameInputKeyTypes.h"

#if GAME_INPUT_SUPPORT

#if UE_GAMEINPUT_SUPPORTS_SENSORS

bool FGameInputGamepadSensorDeviceProcessor::ProcessInput(const FGameInputEventParams& Params)
{
	// Do nothing in this function because all sensor data is float/analog values, so we only want to
	// check it once per-frame and not (potentially) more. 
	return false;
}

bool FGameInputGamepadSensorDeviceProcessor::PostProcessInput(const FGameInputEventParams& Params)
{
	bool bRes = false;

	// Can't do anything for an invalid platform user
	if (!Params.PlatformUserId.IsValid() || !Params.PreviousReading)
	{
		return bRes;
	}

	// Get the current sensor state of this frame.
	GameInputSensorsState SensorState = {};
	if (!Params.PreviousReading->GetSensorsState(&SensorState))
	{
		return bRes;
	}

	// Actually process the sensor analog data 
	bRes |= ProcessGamepadSensorState(Params, SensorState);

	// Track our previous sensor state for comparison on the next frame
	PreviousState = SensorState;

	return bRes;
}

void FGameInputGamepadSensorDeviceProcessor::ClearState(const FGameInputEventParams& Params)
{
	// Can't do anything for an invalid platform user
	if (!Params.PlatformUserId.IsValid())
	{
		return;
	}

	// We can simply process a sensor state where everything is zero
	GameInputSensorsState ZeroValueState = {};
	FMemory::Memset(ZeroValueState, 0);

	ProcessGamepadSensorState(Params, ZeroValueState);

	// Make sure to update the previous state here
	PreviousState = ZeroValueState;
}

bool FGameInputGamepadSensorDeviceProcessor::ProcessGamepadSensorState(const FGameInputEventParams& Params, GameInputSensorsState& SensorState)
{
	const GameInputDeviceInfo* Info = Params.GetDeviceInfo();
	if (!Info || !Info->sensorsInfo)
	{
		return false;
	}
	
	const GameInputSensorsKind DetectedSensorKind = Info->sensorsInfo->supportedSensors;
	
	// This device does not support any sensors. Don't bother trying to get a reading from it.
	if (DetectedSensorKind == GameInputSensorsNone)
	{
		return false;
	}

	bool bHasSensorReading = false;
	
	static constexpr GameInputSensorsKind RequiredMotionDataKinds = (GameInputSensorsGyrometer | GameInputSensorsAccelerometer);
	
	// Orientation, accel, and gyro data 
	if (DetectedSensorKind & RequiredMotionDataKinds)
	{
		const FVector AngularVelocity = { SensorState.angularVelocityInRadPerSecX, SensorState.angularVelocityInRadPerSecY, SensorState.angularVelocityInRadPerSecZ };
		const FVector Accel = { SensorState.accelerationInGX, SensorState.accelerationInGY, SensorState.accelerationInGZ };
		
		const FQuat Orientation(SensorState.orientationW, SensorState.orientationX, SensorState.orientationY, SensorState.orientationZ);
		const FRotator Rotation = Orientation.Rotator();

		// TODO_BH: Unify motion space settings. This is using the "1" setting from other platforms 
		
		Params.MessageHandler->OnMotionDetected(
				FVector(Rotation.Pitch, Rotation.Yaw, Rotation.Roll),
				FVector(AngularVelocity.Z, -AngularVelocity.X, -AngularVelocity.Y),
				FVector::ZeroVector,
				FVector(-Accel.Z, Accel.X, Accel.Y),
				Params.PlatformUserId,
				Params.InputDeviceId
			);

		UE_LOG(LogGameInput, VeryVerbose, TEXT("[%hs] OnMotionDetected PlatUser: %d DeviceId %d  MotionSpace: %d"),
			__func__,
			Params.PlatformUserId.GetInternalId(),
			Params.InputDeviceId.GetId(),
			1);

		bHasSensorReading = true;
	}

	if (DetectedSensorKind & GameInputSensorsCompass)
	{
		// TODO_BH: We have SensorState.headingAccuracy, so perhaps we can have a different deadzone setting for different accuracies.
		OnControllerAnalog(
			Params,
			FGameInputKeys::Sensor_HeadingInDegreesFromMagneticNorth.GetFName(),
			SensorState.headingInDegreesFromMagneticNorth,
			PreviousState.headingInDegreesFromMagneticNorth,
			UE::GameInput::SensorMagneticNorthDeadzone);

		UE_LOG(LogGameInput, VeryVerbose, TEXT("[ProcessGamepadSensorState] (Device %s) Degrees From Magnetic North: %.2f (Accuracy: %s) "),
			*UE::GameInput::LexToString(Params.Device), SensorState.headingInDegreesFromMagneticNorth, *UE::GameInput::LexToString(SensorState.headingAccuracy));
	}
	
	return bHasSensorReading;
}

GameInputKind FGameInputGamepadSensorDeviceProcessor::GetSupportedReadingKind() const
{
	return GameInputKindSensors;
}

#endif	// #if UE_GAMEINPUT_SUPPORTS_SENSORS

#endif	// #if GAME_INPUT_SUPPORT