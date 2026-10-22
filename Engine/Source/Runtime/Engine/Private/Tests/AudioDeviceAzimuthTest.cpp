// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AudioDevice.h"
#include "AudioDeviceManager.h"

namespace AudioDeviceAzimuthTest
{
	struct FCase
	{
		const TCHAR* Name;
		FVector SoundLocation;
		float ExpectedAzimuth;
		float ExpectedAbsoluteAzimuth;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioDeviceAzimuthTest,
	"Audio.Engine.AudioDevice.Azimuth",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAudioDeviceAzimuthTest::RunTest(const FString& Parameters)
{
	using namespace AudioDeviceAzimuthTest;

	FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
	if (!DeviceManager)
	{
		AddInfo(TEXT("Audio is disabled in this process; skipping."));
		return true;
	}

	// A private non-realtime device keeps its listener at the identity transform:
	// at the origin, facing +X, with +Y to the right.
	FAudioDeviceParams Params;
	Params.Scope = EAudioDeviceScope::Unique;
	Params.RenderMode = Audio::EDeviceRenderMode::NonRealtime;
	FAudioDeviceHandle Device = DeviceManager->RequestAudioDevice(Params);
	if (!TestTrue(TEXT("Created a non-realtime audio device"), Device.IsValid()))
	{
		return false;
	}

	// Azimuth is the unsigned angle from straight ahead (0 to 180). Absolute azimuth runs
	// clockwise from straight ahead: 0 front, 90 right, 180 behind, 270 left. The axis cases
	// are the ones that matter: their other component is exactly zero.
	const FCase Cases[] =
	{
		{ TEXT("Front"),      FVector( 1000.0,     0.0, 0.0),   0.0f,   0.0f },
		{ TEXT("FrontRight"), FVector( 1000.0,  1000.0, 0.0),  45.0f,  45.0f },
		{ TEXT("Right"),      FVector(    0.0,  1000.0, 0.0),  90.0f,  90.0f },
		{ TEXT("BackRight"),  FVector(-1000.0,  1000.0, 0.0), 135.0f, 135.0f },
		{ TEXT("Back"),       FVector(-1000.0,     0.0, 0.0), 180.0f, 180.0f },
		{ TEXT("BackLeft"),   FVector(-1000.0, -1000.0, 0.0), 135.0f, 225.0f },
		{ TEXT("Left"),       FVector(    0.0, -1000.0, 0.0),  90.0f, 270.0f },
		{ TEXT("FrontLeft"),  FVector( 1000.0, -1000.0, 0.0),  45.0f, 315.0f },
		// No direction at all: treat as straight ahead rather than favoring a side.
		{ TEXT("AtListener"), FVector::ZeroVector,              90.0f,   0.0f },
	};

	const FSoundAttenuationSettings AttenuationSettings;
	constexpr float ToleranceDegrees = 0.01f;

	for (const FCase& Case : Cases)
	{
		const FAttenuationListenerData ListenerData = FAttenuationListenerData::Create(*Device, 0, FTransform(Case.SoundLocation), AttenuationSettings);

		float Azimuth = -1.0f;
		float AbsoluteAzimuth = -1.0f;
		Device->GetAzimuth(ListenerData, Azimuth, AbsoluteAzimuth);

		TestNearlyEqual(*FString::Printf(TEXT("%s: azimuth"), Case.Name), Azimuth, Case.ExpectedAzimuth, ToleranceDegrees);
		TestNearlyEqual(*FString::Printf(TEXT("%s: absolute azimuth"), Case.Name), AbsoluteAzimuth, Case.ExpectedAbsoluteAzimuth, ToleranceDegrees);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
