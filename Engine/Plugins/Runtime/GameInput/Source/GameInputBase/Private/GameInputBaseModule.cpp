// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameInputBaseModule.h"

#include <atomic>
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "GameInputKeyTypes.h"
#include "GameInputLogging.h"
#include "GameInputUtils.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Tasks/Task.h"

#include "GameInputHapticEndpointFactory.h"
#include "GameInputHaptics.h"
#include "GameInputDeveloperSettings.h"
#include "IAudioEndpoint.h"

#if WITH_EDITOR || WITH_RELOAD
#include "GameInputDeveloperSettings.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "Misc/CoreDelegates.h"
#include "UObject/UObjectGlobals.h"
#endif	// #if WITH_EDITOR || WITH_RELOAD

#define LOCTEXT_NAMESPACE "GameInputBaseModule" 

namespace UE::GameInput
{
	// A singleton pointer to the base GameInput interface.
	// This provides access to reading the input stream, device callbacks, and more.
	static TComPtr<IGameInput> GGameInputInterface;

#if WITH_EDITOR
	// Device polls off the game thread read the settings that the last game-thread call of UGameInputPlatformSettings::Get
	// resolved. In the editor the simulated platform can change while devices are connected, so make one at the start
	// of every frame.
	static FDelegateHandle GRefreshPlatformSettingsOnBeginFrameHandle;

	static void RefreshPlatformSettings()
	{
		UGameInputPlatformSettings::Get();
	}
#endif	// #if WITH_EDITOR

#if WITH_RELOAD
	// A reload can reinstance the settings class, and then it collects the old object. Point the cache at the new object
	// before that, and wait out any device poll off the game thread that may still use the old one.
	// This does not cover the reload itself: the reload has no notification before it reinstances, so from the time the
	// new code is loaded until this runs, a poll off the game thread can read the old object with the new class layout.
	// The settings manager lookup that polls used before had the same window. Do not change the layout of
	// UGameInputPlatformSettings with a live reload while the input thread polls devices.
	static FDelegateHandle GRefreshPlatformSettingsOnReinstancingHandle;

	static void RefreshPlatformSettingsAfterReinstancing()
	{
		UGameInputPlatformSettings::Get();
		FGenericPlatformInputPump::Get().WaitForOffThreadPolls();
	}
#endif	// #if WITH_RELOAD

#if PLATFORM_WINDOWS
	static TAutoConsoleVariable<bool> CVarGameInputReleaseInterfaceOnEngineExit
	(
		TEXT("gameinput.bReleaseInterfaceOnEngineExit"),
		false,
		TEXT("If false, the IGameInput interface is intentionally leaked when the module shuts down during engine exit, and the OS reclaims it when the process ends. "
			 "When the GameInput redistributable service does not respond, the final release can block the game thread for several seconds or crash inside the GameInput runtime."),
		ECVF_Default
	);
#endif	// PLATFORM_WINDOWS
}

#if PLATFORM_WINDOWS
	FCriticalSection FGameInputBaseModule::GameInputCreationLock;
#endif

FGameInputBaseModule& FGameInputBaseModule::Get()
{
	return FModuleManager::LoadModuleChecked<FGameInputBaseModule>(TEXT("GameInputBase"));
}

bool FGameInputBaseModule::IsAvailable()
{
	return FModuleManager::Get().IsModuleLoaded(TEXT("GameInputBase"));
}

void FGameInputBaseModule::StartupModule()
{
	UE_LOGF(LogGameInput, Log, "GameInputBase module startup...");
	
	// We don't care for Game Input if we are running a commandlet, like when we are cooking.
	if (IsRunningCommandlet())
	{
		UE_LOGF(LogGameInput, Log, "GameInputBase module is exiting because IsRunningCommandlet is true. GameInput will not be initialized.");
		return;
	}

	// If there is no project name then we don't need game input either. This means we are in the project launcher
	if (!FApp::HasProjectName())
	{
		UE_LOGF(LogGameInput, Log, "GameInputBase module is exiting because there is no project name. GameInput will not be initialized.");
		return;
	}

	// Unattended app can't receive any user input, so there is no need to try and create the GameInput interface.
	if (FApp::IsUnattended() && !FApp::AllowUnattendedInput())
	{
		UE_LOGF(LogGameInput, Log, "GameInputBase module is exiting because it is unattended (FApp::IsUnattended is true) and thus cannot receive user input. GameInput will not be initialized.");
		return;
	}

	// Doesn't make sense to have headless apps create game input
	if (!FApp::CanEverRender())
	{
		UE_LOGF(LogGameInput, Log, "GameInputBase module is exiting because it cannot render anything (FApp::CanEverRender is false). GameInput will not be initialized.");
		return;
	}

	UE_LOGF(LogGameInput, Log, "Compiled using GameInput major Version: %d", GAMEINPUT_API_VERSION);
	
#if PLATFORM_WINDOWS

	if (!UE::GameInput::HasValidVersionOfGameInput())
	{
		UE_LOGF(LogGameInput, Warning, "[%hs] module is exiting because a valid GameInput version is not installed. GameInput will not be initialized. Is it installed correctly?", __func__);
		return;
	}

	UE_LOGF(LogGameInput, Log, "Executing with detected GameInput Version: %ls", *UE::GameInput::GetInstalledGameInputVersionInfoString());

	// The GameInputCreate function can be expensive on windows (~5s on startup!) so run it in an async task
	UE::Tasks::Launch(UE_SOURCE_LOCATION, [FinishedDelegate = MakeShared<TMulticastDelegate<void(IGameInput*)>>(OnGameInputCreation)]()
	{		
		GameInputCreationLock.Lock();

		const HRESULT HResult = GameInputCreate(&UE::GameInput::GGameInputInterface);
		
		GameInputCreationLock.Unlock();
		
		if (SUCCEEDED(HResult))
		{
			UE_LOGF(LogGameInput, Log, "[FGameInputBaseModule::StartupModule] Successfully created the IGameInput interface");
			UE_LOGF(LogGameInput, Log, "IGameInput in use: %ls", *UE::GameInput::GetGameInputVersionInUseString(UE::GameInput::GGameInputInterface));
		}
		else
		{
			UE_LOGF(LogGameInput, Warning, "Failed to initialize GameInput: 0x%X (%ls)", HResult, *UE::GameInput::GetCompiledGameInputVersionString());
		}

		struct FBroadcastCreationDelegateFunctor
		{
			TSharedPtr<TMulticastDelegate<void(IGameInput*)>> DelegatePtr = nullptr;
			
			explicit FBroadcastCreationDelegateFunctor(TSharedPtr<TMulticastDelegate<void(IGameInput*)>> InDelegatePtr)
				: DelegatePtr(InDelegatePtr)
			{}
			
			void operator()()
			{
				if (DelegatePtr)
				{
					DelegatePtr->Broadcast(UE::GameInput::GGameInputInterface);
				}
			}
		};
		
		// Broadcast the creation delegate on the game thread, because IInputDevice's run only on the game thread.
		// This module start up is running on EnginePreinit. This object is not needed until the actual engine tick
		// when we create our IInputDevices on the platform (IInputDevice::CreateInputDevice).
		// Since we are within an async background task, we cannot gaurantee that this will actually finish
		// by the time the first engine tick occurs. For that reason, we need to broadcast this creation
		// delegate so that the IInputDevice can listen for it an handle it accordingly.
		UE::Tasks::Launch(
			UE_SOURCE_LOCATION,
			FBroadcastCreationDelegateFunctor(FinishedDelegate),
			LowLevelTasks::ETaskPriority::Normal,
			UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
	});

#else 	// PLATFORM_WINDOWS
	
	// Create the Game Input interface
	const HRESULT HResult = GameInputCreate(&UE::GameInput::GGameInputInterface);
	if (SUCCEEDED(HResult))
	{
		UE_LOGF(LogGameInput, Log, "[FGameInputBaseModule::StartupModule] Successfully created the IGameInput interface");
		UE_LOGF(LogGameInput, Log, "IGameInput in use: %ls", *UE::GameInput::GetGameInputVersionInUseString(UE::GameInput::GGameInputInterface));
	}
	else
	{
		UE_LOGF(LogGameInput, Error, "Failed to initialize GameInput: 0x%X (%ls)", HResult, *UE::GameInput::GetCompiledGameInputVersionString());
	}
	OnGameInputCreation.Broadcast(UE::GameInput::GGameInputInterface);
	
#endif	// !PLATFORM_WINDOWS

	InitializeHapticAudioFactory();
	
	InitializeGameInputKeys();
	
#if WITH_EDITOR
	if (GIsEditor)
	{
		UE::GameInput::GRefreshPlatformSettingsOnBeginFrameHandle = FCoreDelegates::OnBeginFrame.AddStatic(&UE::GameInput::RefreshPlatformSettings);
	}
#endif	// #if WITH_EDITOR

#if WITH_RELOAD
	UE::GameInput::GRefreshPlatformSettingsOnReinstancingHandle = FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.AddStatic(&UE::GameInput::RefreshPlatformSettingsAfterReinstancing);
#endif	// #if WITH_RELOAD
}

void FGameInputBaseModule::ShutdownModule()
{
#if WITH_EDITOR
	FCoreDelegates::OnBeginFrame.Remove(UE::GameInput::GRefreshPlatformSettingsOnBeginFrameHandle);
	UE::GameInput::GRefreshPlatformSettingsOnBeginFrameHandle.Reset();
#endif	// #if WITH_EDITOR

#if WITH_RELOAD
	FCoreUObjectDelegates::ReloadReinstancingCompleteDelegate.Remove(UE::GameInput::GRefreshPlatformSettingsOnReinstancingHandle);
	UE::GameInput::GRefreshPlatformSettingsOnReinstancingHandle.Reset();
#endif	// #if WITH_RELOAD

	ShutdownHapticAudioFactory();

#if PLATFORM_WINDOWS
	FScopeLock Lock(&GameInputCreationLock);

	// The final release of IGameInput waits for the GameInput runtime's dispatcher threads. If a dispatcher thread is stuck
	// in an activation of the GameInput service, this blocks the game thread and can crash inside the runtime.
	// The process is about to end, so leak the interface instead and let the OS reclaim it.
	// When the engine is embedded as a library its host process keeps running after engine exit, so release it as usual there.
	if (IsEngineExitRequested() && !GUELibraryOverrideSettings.bIsEmbedded && !UE::GameInput::CVarGameInputReleaseInterfaceOnEngineExit.GetValueOnAnyThread())
	{
		UE_LOGF(LogGameInput, Log, "[%hs] Engine exit requested, skipping the final IGameInput release.", __func__);
		UE::GameInput::GGameInputInterface.Detach();
		return;
	}
#endif

	UE::GameInput::GGameInputInterface.Reset();

}

IGameInput* FGameInputBaseModule::GetGameInput()
{
#if PLATFORM_WINDOWS
	FScopeLock ScopeLock(&GameInputCreationLock);
#endif
	
	return UE::GameInput::GGameInputInterface;
}


void FGameInputBaseModule::InitializeGameInputKeys()
{

	static const FName MenuCategory = TEXT("GameInput");
	EKeys::AddMenuCategoryDisplayInfo(MenuCategory, LOCTEXT("GameInput", "Game Input"), TEXT("GraphEditor.PadEvent_16x"));

	//  
	// Racing Wheel
	//

	// Analog types
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_Brake, LOCTEXT("GameInput_RacingWheel_Brake", "Game Input Racing Wheel Brake"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_Clutch, LOCTEXT("GameInput_RacingWheel_Clutch", "Game Input Racing Wheel Clutch"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_Handbrake, LOCTEXT("GameInput_RacingWheel_Handbrake", "Game Input Racing Wheel Handbrake"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_Throttle, LOCTEXT("GameInput_RacingWheel_Throttle", "Game Input Racing Wheel Throttle"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_Wheel, LOCTEXT("GameInput_RacingWheel_Wheel", "Game Input Racing Wheel"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_PatternShifterGear, LOCTEXT("GameInput_RacingWheel_PatternShifterGear", "Game Input Racing Wheel Pattern Shifter Gear"), FKeyDetails::Axis1D, MenuCategory));

	// Button types
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_None, LOCTEXT("GameInput_RacingWheel_None", "Game Input Racing Wheel None"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_Menu, LOCTEXT("GameInput_RacingWheel_Menu", "Game Input Racing Wheel Menu"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_View, LOCTEXT("GameInput_RacingWheel_View", "Game Input Racing Wheel View"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_PreviousGear, LOCTEXT("GameInput_RacingWheel_PreviousGear", "Game Input Racing Wheel Previous Gear"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::RacingWheel_NextGear, LOCTEXT("GameInput_RacingWheel_NextGear", "Game Input Racing Wheel Next Gear"), FKeyDetails::GamepadKey, MenuCategory));

	//
	// Flight Stick
	//

	// Analog types
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_Roll, LOCTEXT("GameInput_FlightStick_Roll", "Game Input Flight Stick Roll"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_Pitch, LOCTEXT("GameInput_FlightStick_Pitch", "Game Input Flight Stick Pitch"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_Yaw, LOCTEXT("GameInput_FlightStick_Yaw", "Game Input Flight Stick Yaw"), FKeyDetails::Axis1D, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_Throttle, LOCTEXT("GameInput_FlightStick_Throttle", "Game Input Flight Stick Throttle"), FKeyDetails::Axis1D, MenuCategory));

	// Button types
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_None, LOCTEXT("GameInput_FlightStick_None", "Game Input Flight Stick None"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_Menu, LOCTEXT("GameInput_FlightStick_Menu", "Game Input Flight Stick Menu"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_View, LOCTEXT("GameInput_FlightStick_View", "Game Input Flight Stick View"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_FirePrimary, LOCTEXT("GameInput_FlightStick_FirePrimary", "Game Input Flight Stick Fire Primary"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::FlightStick_FireSecondary, LOCTEXT("GameInput_FlightStick_FireSecondary", "Game Input Flight Stick Fire Secondary"), FKeyDetails::GamepadKey, MenuCategory));

	//
	// Arcade Stick    
	//

	// Button Types
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Action1, LOCTEXT("GameInput_ArcadeStick_Action1", "Game Input Arcade Stick Action 1"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Action2, LOCTEXT("GameInput_ArcadeStick_Action2", "Game Input Arcade Stick Action 2"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Action3, LOCTEXT("GameInput_ArcadeStick_Action3", "Game Input Arcade Stick Action 3"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Action4, LOCTEXT("GameInput_ArcadeStick_Action4", "Game Input Arcade Stick Action 4"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Action5, LOCTEXT("GameInput_ArcadeStick_Action5", "Game Input Arcade Stick Action 5"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Action6, LOCTEXT("GameInput_ArcadeStick_Action6", "Game Input Arcade Stick Action 6"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Special1, LOCTEXT("GameInput_ArcadeStick_Special1", "Game Input Arcade Stick Special 1"), FKeyDetails::GamepadKey, MenuCategory));
	EKeys::AddKey(FKeyDetails(FGameInputKeys::ArcadeStick_Special2, LOCTEXT("GameInput_ArcadeStick_Special2", "Game Input Arcade Stick Special 2"), FKeyDetails::GamepadKey, MenuCategory));
	
	//
	// Sensor Types
	//
	
	// Analog types
	EKeys::AddKey(FKeyDetails(FGameInputKeys::Sensor_HeadingInDegreesFromMagneticNorth, LOCTEXT("GameInput_Sensor_HeadingInDegreesFromMagneticNorth", "Game Input Heading From Magnetic North (In Degrees)"), FKeyDetails::Axis1D, MenuCategory));

}

void FGameInputBaseModule::InitializeHapticAudioFactory()
{
	// Create the haptic endpoint factory early — before the audio device initializes
	// and calls InitializeSoundSubmixes. If we create it later (e.g. in IGameInputDeviceInterface
	// ctor, which runs on first input tick), the endpoint submix will already have been
	// initialized with a dummy factory and our CreateNewEndpointInstance will never be called.
	if (!GetDefault<UGameInputDeveloperSettings>()->IsHapticSupportEnabled()
		|| !FGenericPlatformMisc::IsPreferredInputDevice(TEXT("GameInput")))
	{
		return;
	}

	// Without the haptic-ready device status no device is ever initialized, and an implemented endpoint would make the
	// mixer render every endpoint submix of this type for nothing. Mirror the gate on the status registration in
	// IGameInputDeviceInterface.
	constexpr bool bClientCreatedWithHapticsApi = (GAMEINPUT_API_VERSION >= 3);
	if (!bClientCreatedWithHapticsApi)
	{
		return;
	}

#if !PLATFORM_WINDOWS
	// On Windows the interface is created on a background task and may not exist yet, so the runtime check there is
	// left to the status registration.
	if (!UE::GameInput::GGameInputInterface || !UE::GameInput::IsHapticInfoSupportedV3(UE::GameInput::GGameInputInterface.Get()))
	{
		return;
	}
#endif	// !PLATFORM_WINDOWS

	UE_LOGF(LogGameInput, Log, "GameInputBase: creating haptic endpoint factory (Vibration Output)");

	HapticAudioFactory = MakeUnique<FGameInputHapticEndpointFactory>();
}

void FGameInputBaseModule::ShutdownHapticAudioFactory()
{
	HapticAudioFactory.Reset();
}

IMPLEMENT_MODULE(FGameInputBaseModule, GameInputBase)

#undef LOCTEXT_NAMESPACE
