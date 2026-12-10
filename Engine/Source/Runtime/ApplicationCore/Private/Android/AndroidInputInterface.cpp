// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Android/AndroidInputInterface.h"
#include "Android/AndroidJNI.h"
#include "Android/AndroidApplication.h"
#if USE_ANDROID_INPUT
#include "Android/AndroidEventManager.h"
#include "Android/AndroidJniGameActivity.h"
#include "Android/AndroidJniGameControllerManager.h"
#include "Android/AndroidJniGestureManager.h"
//#include "AndroidInputDeviceMappings.h"
#include "Misc/ConfigCacheIni.h"
#include "IInputDevice.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "HAL/ThreadingBase.h"
#include "Misc/CallbackDevice.h"
#include "Misc/CoreDelegates.h"
#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"
#include "IHapticDevice.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "GenericPlatform/InputDeviceRegistry.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Containers/Ticker.h"

#ifndef ANDROID_GAMEPAD_TRIGGER_THRESHOLD
	#define ANDROID_GAMEPAD_TRIGGER_THRESHOLD	0.30f
#endif 

TArray<TouchInput> FAndroidInputInterface::TouchInputStack = TArray<TouchInput>();
TArray<GestureInput> FAndroidInputInterface::GestureInputStack = TArray<GestureInput>();
FCriticalSection FAndroidInputInterface::TouchInputCriticalSection;
TWeakPtr<FGenericWindow> FAndroidInputInterface::PrimaryWindow;

TInputDeviceMap<FString> FAndroidInputInterface::InternalDeviceIdMappings;
TMap<int32, FAndroidInputDeviceInfo> FAndroidInputInterface::InputDeviceInfoMap;
TMap<FInputDeviceId, FAndroidGamepadDeviceMapping> FAndroidInputInterface::GameControllerDataMap;
TMap<FInputDeviceId, TWeakPtr<FGenericWindow>> FAndroidInputInterface::InputMappedSurfaces;
TArray<FInputDeviceId> FAndroidInputInterface::FreeSurfaceInputDeviceIds;
TArray<int32> FAndroidInputInterface::GameControllerIdMapping;

namespace
{
	// True while the native Android gesture detector is installed; install/teardown happen only on transitions.
	// Touched only from the game thread (cvar sink + engine-init delegate), so no synchronization is needed.
	bool GNativeGestureManagerInstalled = false;

	// Match the native Android gesture detector to (Input.EnableGestureRecognizer && Input.EnableNativeGestureRecognition).
	void UpdateNativeGestureManager()
	{
		using namespace UE::Jni;

		const bool bDesired = FPlatformApplicationMisc::IsGestureRecognizerEnabled() && FPlatformApplicationMisc::AreNativeGesturesEnabled();
		if (bDesired == GNativeGestureManagerInstalled)
		{
			return;
		}

		FGameActivity* Activity = FGameActivity::Get();
		if (Activity == nullptr)
		{
			// Activity not ready yet (e.g. cvar changed very early); a later call will retry.
			return;
		}

		if (bDesired)
		{
			FGameActivity::initGestureManager(Activity);
		}
		else
		{
			FGameActivity::releaseGestureManager(Activity);
		}
		GNativeGestureManagerInstalled = bDesired;
	}
}

FName FAndroidInputInterface::InputClassName_DefaultMobileTouch;
FName FAndroidInputInterface::InputClassName_DefaultGamepad;
FString FAndroidInputInterface::HardwareDeviceIdentifier_DefaultMobileTouch;
FString FAndroidInputInterface::HardwareDeviceIdentifier_DefaultGamepad;

int32 FAndroidInputInterface::CurrentVibeIntensity;
int32 FAndroidInputInterface::MaxVibeTime = 1000;
double FAndroidInputInterface::LastVibeUpdateTime = 0.0;
FForceFeedbackValues FAndroidInputInterface::VibeValues;

bool FAndroidInputInterface::bAllowControllers = true;
bool FAndroidInputInterface::bBlockAndroidKeysOnControllers = false;
bool FAndroidInputInterface::bControllersBlockDeviceFeedback = false;

FGamepadKeyNames::Type FAndroidInputInterface::ButtonMapping[MAX_NUM_CONTROLLER_BUTTONS];
float FAndroidInputInterface::InitialButtonRepeatDelay;
float FAndroidInputInterface::ButtonRepeatDelay;

TArray<FDeferredAndroidMessage> FAndroidInputInterface::DeferredMessages;
int32 FAndroidInputInterface::DeferredMessageQueueDroppedCount   = 0;
TSet<int32> FAndroidInputInterface::DeferredKeysDown;

TArray<FAndroidInputInterface::MotionData> FAndroidInputInterface::MotionDataStack
	= TArray<FAndroidInputInterface::MotionData>();

TArray<FAndroidInputInterface::MouseData> FAndroidInputInterface::MouseDataStack
	= TArray<FAndroidInputInterface::MouseData>();

float GAndroidVibrationThreshold = 0.3f;
static FAutoConsoleVariableRef CVarAndroidVibrationThreshold(
	TEXT("Android.VibrationThreshold"),
	GAndroidVibrationThreshold,
	TEXT("If set above 0.0 acts as on/off threshold for device vibrator (Default: 0.3)"),
	ECVF_Default);

int32 GAndroidUseControllerFeedback = 1;
static FAutoConsoleVariableRef CVarAndroidUseControllerFeedback(
	TEXT("Android.UseControllerFeedback"),
	GAndroidUseControllerFeedback,
	TEXT("If set to non-zero, controllers with force feedback support will be active (Default: 1)"),
	ECVF_Default);

int32 GAndroidOldXBoxWirelessFirmware = 0;
static FAutoConsoleVariableRef CVarAndroidOldXBoxWirelessFirmware(
	TEXT("Android.OldXBoxWirelessFirmware"),
	GAndroidOldXBoxWirelessFirmware,
	TEXT("Determines how XBox Wireless controller mapping is handled. 0 assumes new firmware, 1 will use old firmware mapping (Default: 0)"),
	ECVF_Default);

int32 AndroidUnifyMotionSpace = 1;
static FAutoConsoleVariableRef CVarAndroidUnifyMotionSpace(
	TEXT("Android.UnifyMotionSpace"),
	AndroidUnifyMotionSpace,
	TEXT("If set to non-zero, acceleration, gravity, and rotation rate will all be in the same coordinate space. 0 for legacy behaviour. 1 (default as of 5.5) will match Unreal's coordinate space (left-handed, z-up, etc). 2 will be right-handed by swapping x and y. Non-zero also forces rotation rate units to be radians/s and acceleration units to be g."),
	ECVF_Default);

bool AndroidEnableInputDeviceListener = true;
static FAutoConsoleVariableRef CVarAndroidEnableInputDeviceListener(
	TEXT("Android.EnableInputDeviceListener"),
	AndroidEnableInputDeviceListener,
	TEXT("Determines how to detect gamepad connection/disconnection. true for using InputDeviceListener. false for using the gamepad input events (Default: true)"),
	ECVF_Default);

bool AndroidUseDefaultGamepadHardwareDeviceId = false;
static FAutoConsoleVariableRef CVarAndroidUseDefaultGamepadHardwareDeviceId(
	TEXT("Android.UseDefaultGamepadHardwareDeviceId"),
	AndroidUseDefaultGamepadHardwareDeviceId,
	TEXT("Determines the HardwareDeviceIdentifier registered for a connected gamepad. true registers the default 'Gamepad' identifier, which resolves against UInputPlatformSettings::HardwareDevices. "
	  "false registers the per-device Android controller descriptor, which does not resolve because it is obfuscated (Default: false)"),
	ECVF_Default);

using namespace GameControllerMapping;

bool AndroidThunkCpp_InitGameControllerManager()
{
	using namespace UE::Jni;

	bool bGCMCreated = FGameActivity::createGameControllerManager(FGameActivity::Get());
	if (bGCMCreated)
	{
		FScopedJavaObject<FGameControllerManager*> GameControllerManagerObj = FGameActivity::gameControllerManager.Get(FGameActivity::Get());
		if (GameControllerManagerObj)
		{
			FGameControllerManager::scanDevices(*GameControllerManagerObj);
			return true;
		}
	}

	return false;
}

void JNICALL UE::Jni::FGameControllerManager::nativeOnInputDeviceStateEvent(JNIEnv* env, jobject thiz, jint device_id, jint state, jint type)
{
	InputDeviceStateEvent StateEvent = static_cast<InputDeviceStateEvent>(state);
	InputDeviceType DeviceType = static_cast<InputDeviceType>(type);
	FAndroidInputInterface::HandleInputDeviceStateEvent(device_id, StateEvent, DeviceType);
}

void JNICALL UE::Jni::FGestureManager::nativeGestureBegin(JNIEnv* jenv, jclass clazz, jint deviceId, jint gestureType, jfloat deltaX, jfloat deltaY)
{
	FAndroidInputInterface::QueueGestureInput(deviceId, gestureType, EGesturePhase::Started, deltaX, deltaY);
}

void JNICALL UE::Jni::FGestureManager::nativeGestureUpdate(JNIEnv* jenv, jclass clazz, jint deviceId, jint gestureType, jfloat deltaX, jfloat deltaY)
{
	FAndroidInputInterface::QueueGestureInput(deviceId, gestureType, EGesturePhase::Update, deltaX, deltaY);
}

void JNICALL UE::Jni::FGestureManager::nativeGestureEnd(JNIEnv* jenv, jclass clazz, jint deviceId, jint gestureType, jfloat deltaX, jfloat deltaY)
{
	FAndroidInputInterface::QueueGestureInput(deviceId, gestureType, EGesturePhase::Ended, deltaX, deltaY);
}

void FAndroidGamepadDeviceMapping::Init(const int32 InVendorId, const int32 InProductId, const FName DeviceName)
{
	TSharedPtr<FAndroidGameControllerMapper> ControllerMapper = FAndroidGameControllerMapper::GetInstance().Pin();
	check(ControllerMapper.IsValid());

	DeviceConfig = ControllerMapper->GetDeviceConfig(InVendorId, InProductId, DeviceName);

	ResetRuntimeData();
}

TSharedRef< FAndroidInputInterface > FAndroidInputInterface::Create(const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler, const TSharedPtr< ICursor >& InCursor)
{
	return MakeShareable(new FAndroidInputInterface(InMessageHandler, InCursor));
}

FAndroidInputInterface::~FAndroidInputInterface()
{
}

namespace AndroidKeyNames
{
	const FGamepadKeyNames::Type Android_Back("Android_Back");
	const FGamepadKeyNames::Type Android_Menu("Android_Menu");
}

FAndroidInputInterface::FAndroidInputInterface(const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler, const TSharedPtr< ICursor >& InCursor)
	: MessageHandler( InMessageHandler )
	, Cursor(InCursor)
{
	GConfig->GetBool(TEXT("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings"), TEXT("bAllowControllers"), bAllowControllers, GEngineIni);
	GConfig->GetBool(TEXT("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings"), TEXT("bBlockAndroidKeysOnControllers"), bBlockAndroidKeysOnControllers, GEngineIni);
	GConfig->GetBool(TEXT("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings"), TEXT("bControllersBlockDeviceFeedback"), bControllersBlockDeviceFeedback, GEngineIni);

	ButtonMapping[0] = FGamepadKeyNames::FaceButtonBottom;
	ButtonMapping[1] = FGamepadKeyNames::FaceButtonRight;
	ButtonMapping[2] = FGamepadKeyNames::FaceButtonLeft;
	ButtonMapping[3] = FGamepadKeyNames::FaceButtonTop;
	ButtonMapping[4] = FGamepadKeyNames::LeftShoulder;
	ButtonMapping[5] = FGamepadKeyNames::RightShoulder;
	ButtonMapping[6] = FGamepadKeyNames::SpecialRight;
	ButtonMapping[7] = FGamepadKeyNames::SpecialLeft;
	ButtonMapping[8] = FGamepadKeyNames::LeftThumb;
	ButtonMapping[9] = FGamepadKeyNames::RightThumb;
	ButtonMapping[10] = FGamepadKeyNames::LeftTriggerThreshold;
	ButtonMapping[11] = FGamepadKeyNames::RightTriggerThreshold;
	ButtonMapping[12] = FGamepadKeyNames::DPadUp;
	ButtonMapping[13] = FGamepadKeyNames::DPadDown;
	ButtonMapping[14] = FGamepadKeyNames::DPadLeft;
	ButtonMapping[15] = FGamepadKeyNames::DPadRight;
	ButtonMapping[16] = AndroidKeyNames::Android_Back;  // Technically just an alias for SpecialLeft
	ButtonMapping[17] = AndroidKeyNames::Android_Menu;  // Technically just an alias for SpecialRight

	// Virtual buttons
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 0] = FGamepadKeyNames::LeftStickLeft;
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 1] = FGamepadKeyNames::LeftStickRight;
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 2] = FGamepadKeyNames::LeftStickUp;
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 3] = FGamepadKeyNames::LeftStickDown;
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 4] = FGamepadKeyNames::RightStickLeft;
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 5] = FGamepadKeyNames::RightStickRight;
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 6] = FGamepadKeyNames::RightStickUp;
	ButtonMapping[MAX_NUM_PHYSICAL_CONTROLLER_BUTTONS + 7] = FGamepadKeyNames::RightStickDown;

	InitialButtonRepeatDelay = 0.2f;
	ButtonRepeatDelay = 0.1f;

	GConfig->GetFloat(TEXT("/Script/Engine.InputSettings"), TEXT("InitialButtonRepeatDelay"), InitialButtonRepeatDelay, GInputIni);
	GConfig->GetFloat(TEXT("/Script/Engine.InputSettings"), TEXT("ButtonRepeatDelay"), ButtonRepeatDelay, GInputIni);

	CurrentVibeIntensity = 0;
	FMemory::Memset(VibeValues, 0);
	
	InputDeviceInfoMap.Empty();
	GameControllerDataMap.Empty();
	GameControllerIdMapping.Empty();

	InputClassName_DefaultMobileTouch = TEXT("DefaultMobileTouch");
	InputClassName_DefaultGamepad = TEXT("DefaultGamepad");
	HardwareDeviceIdentifier_DefaultMobileTouch = TEXT("MobileTouch");
	HardwareDeviceIdentifier_DefaultGamepad = TEXT("Gamepad");

	if (AndroidEnableInputDeviceListener)
	{
		extern bool AndroidThunkCpp_InitGameControllerManager();
		if (!AndroidThunkCpp_InitGameControllerManager())
		{
			UE_LOGF(LogAndroid, Error, "GameControllerManager initialization failed!");
		}
	}

	// Create the controller mapper singleton now. Its lazy GetInstance initialization has no
	// synchronization, so the game thread must be the first caller.
	GameControllerMapping::FAndroidGameControllerMapper::GetInstance();

	// Drive the native gesture detector from Input.EnableNativeGestureRecognition instead of installing it here:
	// this constructor runs before device profiles / -dpcvars are applied, so evaluate the settled cvar on
	// engine-init-complete and react to later runtime changes via a console-variable sink.
	static bool bRegisteredNativeGestureLifecycle = false;
	if (!bRegisteredNativeGestureLifecycle)
	{
		bRegisteredNativeGestureLifecycle = true;
		const FConsoleVariableDelegate GestureSink = FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { UpdateNativeGestureManager(); });
		if (IConsoleVariable* CVarNativeGestures = IConsoleManager::Get().FindConsoleVariable(TEXT("Input.EnableNativeGestureRecognition")))
		{
			CVarNativeGestures->SetOnChangedCallback(GestureSink);
		}
		if (IConsoleVariable* CVarGestureRecognizer = IConsoleManager::Get().FindConsoleVariable(TEXT("Input.EnableGestureRecognizer")))
		{
			CVarGestureRecognizer->SetOnChangedCallback(GestureSink);
		}
		FCoreDelegates::OnFEngineLoopInitComplete.AddStatic(&UpdateNativeGestureManager);
	}
}

// all game controller data will be kept for future reconnections
void FAndroidInputInterface::ResetGamepadAssignments()
{
	FScopeLock Lock(&TouchInputCriticalSection);

	TArray<int32> GameControllerToRemove;
	for (const TPair<int32, FAndroidInputDeviceInfo>& KVPair : InputDeviceInfoMap)
	{
		const FAndroidInputDeviceInfo& DeviceInfo = KVPair.Value;
		if (DeviceInfo.DeviceType == InputDeviceType::GameController)
		{
			if ((DeviceInfo.DeviceState == MappingState::Valid))
			{
				MapControllerToPlayer(DeviceInfo.Descriptor, EInputDeviceConnectionState::Disconnected);
			}
			GameControllerToRemove.Push(KVPair.Key);
		}
	}

	for (int32 DeviceId : GameControllerToRemove)
	{
		InputDeviceInfoMap.Remove(DeviceId);
	}
}

void FAndroidInputInterface::ResetGamepadAssignmentToController(int32 ControllerId)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	if (GetInputDeviceByControllerId(ControllerId, &DeviceInfo))
	{
		if (DeviceInfo->DeviceState == MappingState::Valid)
		{
			MapControllerToPlayer(DeviceInfo->Descriptor, EInputDeviceConnectionState::Disconnected);
		}

		InputDeviceInfoMap.Remove(DeviceInfo->DeviceId);
	}
}

bool FAndroidInputInterface::IsControllerAssignedToGamepad(int32 ControllerId)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	if (GetInputDeviceByControllerId(ControllerId, &DeviceInfo))
	{
		MappingState PotentState = AndroidEnableInputDeviceListener ? MappingState::ToValidate : MappingState::Valid;
		return (DeviceInfo->DeviceState >= PotentState);
	}
	return false;
}

const FInputDeviceId FAndroidInputInterface::GetMappedInputDeviceId(int32 ControllerId)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	if (GetInputDeviceByControllerId(ControllerId, &DeviceInfo))
	{
		MappingState PotentState = AndroidEnableInputDeviceListener ? MappingState::ToValidate : MappingState::Valid;
		if (DeviceInfo->DeviceState >= PotentState)
		{
			return InternalDeviceIdMappings.FindDeviceId(DeviceInfo->Descriptor);
		}
	}

	return INPUTDEVICEID_NONE;
}

const FName FAndroidInputInterface::GetGamepadControllerName(int32 ControllerId)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	if (GetInputDeviceByControllerId(ControllerId, &DeviceInfo))
	{
		MappingState PotentState = AndroidEnableInputDeviceListener ? MappingState::ToValidate : MappingState::Valid;
		if (DeviceInfo->DeviceState >= PotentState)
		{
			return DeviceInfo->Name;
		}
	}
	return InputClassName_DefaultGamepad;
}

void FAndroidInputInterface::SetMessageHandler( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler )
{
	MessageHandler = InMessageHandler;

	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([&InMessageHandler](const TSharedPtr<IInputDevice>& Device)
		{
			Device->SetMessageHandler(InMessageHandler);
		});
	}
}

TArray<TSharedPtr<IInputDevice>> FAndroidInputInterface::GetAllInputDevices() const
{
	return OwningApplication ? OwningApplication->GetExternalInputDevices() : TArray<TSharedPtr<IInputDevice>>();
}

void FAndroidInputInterface::MapControllerToPlayer(const FString& ControllerDescriptor, EInputDeviceConnectionState State)
{
	IPlatformInputDeviceMapper& DeviceMapper = IPlatformInputDeviceMapper::Get();

	FInputDeviceId DeviceId = InternalDeviceIdMappings.GetOrCreateDeviceId(ControllerDescriptor);
	check(DeviceId != INPUTDEVICEID_NONE);

	FPlatformUserId PlatformUserId = PLATFORMUSERID_NONE;
	if (State == EInputDeviceConnectionState::Connected)
	{
		PlatformUserId = DeviceMapper.GetUserForInputDevice(DeviceId);
		if (PlatformUserId == PLATFORMUSERID_NONE)
		{
			PlatformUserId = DeviceMapper.GetPlatformUserForNewlyConnectedDevice();
		}

		// Find the device name from InputDeviceInfoMap by matching descriptor.
		FName DeviceName = InputClassName_DefaultGamepad;
		for (const TPair<int32, FAndroidInputDeviceInfo>& Pair : InputDeviceInfoMap)
		{
			if (Pair.Value.Descriptor == ControllerDescriptor)
			{
				if (!Pair.Value.Name.IsNone())
				{
					DeviceName = Pair.Value.Name;
				}
				break;
			}
		}

		FInputDeviceDescriptor Desc;
		Desc.InputDeviceName          = DeviceName;
		Desc.HardwareDeviceHandle     = DeviceId;
		///The FInputDeviceScope::HardwareDeviceIdentifier has to be one of values in UInputPlatformSettings::HardwareDevices.
		// This is a temp solution with a hardcoded string which can be mapped to FHardwareDeviceIdentifier::DefaultGamepad.
		// TODO: Future improvement is needed to acquire them by values in the Android input device info.
		Desc.HardwareDeviceIdentifier = AndroidUseDefaultGamepadHardwareDeviceId
			? FName(*HardwareDeviceIdentifier_DefaultGamepad)
			: FName(*ControllerDescriptor);
		FInputDeviceRegistry::RegisterDevice(Desc);
	}
	else if (State == EInputDeviceConnectionState::Disconnected)
	{
		PlatformUserId = DeviceMapper.GetUserForInputDevice(DeviceId);
	}
	check(PlatformUserId != PLATFORMUSERID_NONE);

	DeviceMapper.Internal_MapInputDeviceToUser(DeviceId, PlatformUserId, State);
}

extern bool AndroidThunkCpp_GetInputDeviceInfo(int32 deviceId, FAndroidInputDeviceInfo &results);
extern void AndroidThunkCpp_PushSensorEvents();

void FAndroidInputInterface::Tick(float DeltaTime)
{
	// This work must stay on the game thread:
	//  - The sensor push is a blocking JNI call. It re-enters nativeHandleSensorEvents and
	//    QueueMotionData on the calling thread, and a polled device method must not block.
	//  - Gamepad discovery blocks in AndroidThunkCpp_GetInputDeviceInfo and fires the
	//    device-connection delegates.
	//  - Vibration output is a JNI call every frame, which does not belong on the input thread.

	// Push the sensor events before the lock so that the callback can queue them. The input device
	// drains MotionDataStack in the PollAllDevices call after this Tick, so the samples reach this frame.
	AndroidThunkCpp_PushSensorEvents();

	FScopeLock Lock(&TouchInputCriticalSection);

	// Update device vibe motor with latest values (only one motor so look at combination of all values to pick state)
	UpdateVibeMotors();

	// Check for gamepads needing activating/validation if enabled
	if (bAllowControllers)
	{
		MappingState StateToCheck = AndroidEnableInputDeviceListener ? MappingState::ToActivate : MappingState::ToValidate;
		MappingState StateSwitchTo = AndroidEnableInputDeviceListener ? MappingState::ToValidate : MappingState::Valid;

		TArray<int32> DeviceToRemove;
		for (TPair<int32, FAndroidInputDeviceInfo>& KVPair : InputDeviceInfoMap)
		{
			FAndroidInputDeviceInfo& CurrentDevice = KVPair.Value;
			if (CurrentDevice.DeviceState == StateToCheck)
			{
				// Query for the device type from Java side
				if (AndroidThunkCpp_GetInputDeviceInfo(CurrentDevice.DeviceId, CurrentDevice))
				{
					// Ensure for not recording duplicated devices, even though a previously assigned controller will be removed when disconnected.
					for (const TPair<int32, FAndroidInputDeviceInfo>& Pair : InputDeviceInfoMap)
					{
						if (Pair.Value.DeviceState < StateSwitchTo) // bypass all ToActivate devices
							continue;

						if (Pair.Value.Descriptor.Equals(CurrentDevice.Descriptor))
						{
							DeviceToRemove.Push(Pair.Key);
							UE_LOGF(LogAndroid, Error, "Found input device with same descriptor! DeviceId = %d, DeviceName=%ls, Descriptor=%ls",
								Pair.Key, *(Pair.Value.Name.ToString()), *(Pair.Value.Descriptor));
						}
					}

					CurrentDevice.DeviceState = StateSwitchTo;

					if (CurrentDevice.DeviceType == InputDeviceType::GameController)
					{
						FInputDeviceId InputDeviceId = InternalDeviceIdMappings.FindDeviceId(CurrentDevice.Descriptor);
						if (InputDeviceId == INPUTDEVICEID_NONE)
						{
							FAndroidGamepadDeviceMapping DeviceData(CurrentDevice.VendorId, CurrentDevice.ProductId, CurrentDevice.Name);
							InputDeviceId = InternalDeviceIdMappings.GetOrCreateDeviceId(CurrentDevice.Descriptor);
							GameControllerDataMap.Add(InputDeviceId, DeviceData);
						}
					}

					UE_LOGF(LogAndroid, Log,
						"New input device recorded: ControllerId = %d, DeviceId=%d, ControllerType=%d, DeviceName=%ls, Descriptor=%ls, FeedbackMotorCount=%d",
						FindControllerId(CurrentDevice.DeviceId), CurrentDevice.DeviceId, CurrentDevice.DeviceType,
						*(CurrentDevice.Name.ToString()), *CurrentDevice.Descriptor, CurrentDevice.FeedbackMotorCount);
				}
				else
				{
					// Couldn't get the device info from Java side. Discard this device.
					DeviceToRemove.Push(KVPair.Key);
					UE_LOGF(LogAndroid, Error, "Failed to assign gamepad controller %d: DeviceId=%d", FindControllerId(KVPair.Key), CurrentDevice.DeviceId);
				}
			}
		}

		if (DeviceToRemove.Num() > 0)
		{
			for (int32 DeviceId : DeviceToRemove)
			{
				InputDeviceInfoMap.Remove(DeviceId);
			}

			DumpInputDevices();
		}
	}

	// Send the controller vibration state (written by the force-feedback setters) to the hardware
	// here. This keeps the blocking JNI vibrator calls off the polled dispatch path.
	if (bAllowControllers && GAndroidUseControllerFeedback != 0)
	{
		for (TPair<int32, FAndroidInputDeviceInfo>& KVPair : InputDeviceInfoMap)
		{
			const FAndroidInputDeviceInfo& DeviceInfo = KVPair.Value;
			if (DeviceInfo.DeviceState != MappingState::Valid ||
				DeviceInfo.DeviceType != InputDeviceType::GameController ||
				DeviceInfo.FeedbackMotorCount <= 0)
			{
				continue;
			}

			const FInputDeviceId InputDeviceId = InternalDeviceIdMappings.FindDeviceId(DeviceInfo.Descriptor);
			FAndroidGamepadDeviceMapping* DeviceData = (InputDeviceId != INPUTDEVICEID_NONE) ? GameControllerDataMap.Find(InputDeviceId) : nullptr;
			if (DeviceData == nullptr || !DeviceData->DeviceConfig.IsValid())
			{
				continue;
			}

			UpdateControllerVibeMotors(DeviceInfo.DeviceId, DeviceData->DeviceConfig.Pin()->ControllerClass, DeviceData->ControllerVibeState);
		}
	}
}

void FAndroidInputInterface::SetLightColor(int32 ControllerId, FColor Color)
{
	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([ControllerId, Color](const TSharedPtr<IInputDevice>& Device)
		{
			Device->SetLightColor(ControllerId, Color);
		});
	}
}

void FAndroidInputInterface::ResetLightColor(int32 ControllerId)
{
	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([ControllerId](const TSharedPtr<IInputDevice>& Device)
		{
			Device->ResetLightColor(ControllerId);
		});
	}
}

void FAndroidInputInterface::SetForceFeedbackChannelValue(int32 ControllerId, FForceFeedbackChannelType ChannelType, float Value)
{
	bool bDidFeedback = false;
	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([ControllerId, ChannelType, Value, &bDidFeedback](const TSharedPtr<IInputDevice>& Device)
		{
			if (Device->SupportsForceFeedback(ControllerId))
			{
				bDidFeedback = true;
				Device->SetChannelValue(ControllerId, ChannelType, Value);
			}
		});
	}

	// Guards the device maps and the vibration state that Tick reads. The forwarding to external
	// devices above stays outside the lock, because their output paths must not run under it.
	FScopeLock Lock(&TouchInputCriticalSection);

	// If didn't already assign feedback and active controller has feedback support use it, if enabled
	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	FAndroidGamepadDeviceMapping* DeviceData = nullptr;
	bool Succeeded = GetInputDeviceByControllerId(ControllerId, &DeviceInfo, &DeviceData);
	if (Succeeded && !bDidFeedback &&
		IsControllerAssignedToGamepad(ControllerId) &&
		GAndroidUseControllerFeedback != 0 &&
		DeviceInfo->FeedbackMotorCount > 0)
	{
		switch (ChannelType)
		{
			case FForceFeedbackChannelType::LEFT_LARGE:
				DeviceData->ControllerVibeState.VibeValues.LeftLarge = Value;
				break;

			case FForceFeedbackChannelType::LEFT_SMALL:
				DeviceData->ControllerVibeState.VibeValues.LeftSmall = Value;
				break;

			case FForceFeedbackChannelType::RIGHT_LARGE:
				DeviceData->ControllerVibeState.VibeValues.RightLarge = Value;
				break;

			case FForceFeedbackChannelType::RIGHT_SMALL:
				DeviceData->ControllerVibeState.VibeValues.RightSmall = Value;
				break;

			default:
				// Unknown channel, so ignore it
			break;
		}
		bDidFeedback = true;
	}

	bDidFeedback |= IsGamepadAttached() && bControllersBlockDeviceFeedback;

	// If controller handled force feedback don't do it on the phone
	if (bDidFeedback)
	{
		VibeValues.LeftLarge = VibeValues.RightLarge = VibeValues.LeftSmall = VibeValues.RightSmall = 0.0f;
		return;
	}

	// Note: only one motor on Android at the moment, but remember all the settings
	// update will look at combination of all values to pick state

	// Save a copy of the value for future comparison
	switch (ChannelType)
	{
		case FForceFeedbackChannelType::LEFT_LARGE:
			VibeValues.LeftLarge = Value;
			break;

		case FForceFeedbackChannelType::LEFT_SMALL:
			VibeValues.LeftSmall = Value;
			break;

		case FForceFeedbackChannelType::RIGHT_LARGE:
			VibeValues.RightLarge = Value;
			break;

		case FForceFeedbackChannelType::RIGHT_SMALL:
			VibeValues.RightSmall = Value;
			break;

		default:
			// Unknown channel, so ignore it
			break;
	}
}

void FAndroidInputInterface::SetForceFeedbackChannelValues(int32 ControllerId, const FForceFeedbackValues &Values)
{
	bool bDidFeedback = false;
	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([ControllerId, &Values, &bDidFeedback](const TSharedPtr<IInputDevice>& Device)
		{
			if (Device->SupportsForceFeedback(ControllerId))
			{
				bDidFeedback = true;
				Device->SetChannelValues(ControllerId, Values);
			}
		});
	}

	// See the locking note in SetForceFeedbackChannelValue.
	FScopeLock Lock(&TouchInputCriticalSection);

	// If didn't already assign feedback and active controller has feedback support use it, if enabled
	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	FAndroidGamepadDeviceMapping* DeviceData = nullptr;
	bool Succeeded = GetInputDeviceByControllerId(ControllerId, &DeviceInfo, &DeviceData);
	if (Succeeded && !bDidFeedback &&
		IsControllerAssignedToGamepad(ControllerId) &&
		GAndroidUseControllerFeedback != 0 &&
		DeviceInfo->FeedbackMotorCount > 0)
	{
		DeviceData->ControllerVibeState.VibeValues = Values;
		bDidFeedback = true;
	}

	bDidFeedback |= IsGamepadAttached() && bControllersBlockDeviceFeedback;

	// If controller handled force feedback don't do it on the phone
	if (bDidFeedback)
	{
		VibeValues.LeftLarge = VibeValues.RightLarge = VibeValues.LeftSmall = VibeValues.RightSmall = 0.0f;
	}
	else
	{
		VibeValues = Values;
	}
}

void FAndroidInputInterface::SetHapticFeedbackValues(int32 ControllerId, int32 Hand, const FHapticFeedbackValues& Values)
{
	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([ControllerId, Hand, &Values](const TSharedPtr<IInputDevice>& Device)
		{
			IHapticDevice* HapticDevice = Device->GetHapticDevice();
			if (HapticDevice)
			{
				HapticDevice->SetHapticFeedbackValues(ControllerId, Hand, Values);
			}
		});
	}
}

extern bool AndroidThunkCpp_IsGamepadAttached();

bool FAndroidInputInterface::IsGamepadAttached() const
{
	// Check for gamepads that have already been validated
	{
		FScopeLock Lock(&TouchInputCriticalSection);
		for (TPair<int32, FAndroidInputDeviceInfo> KVP : InputDeviceInfoMap)
		{
			const FAndroidInputDeviceInfo& CurrentDevice = KVP.Value;

			if ((CurrentDevice.DeviceType == InputDeviceType::GameController) &&
				(CurrentDevice.DeviceState == MappingState::Valid))
			{
				return true;
			}
		}
	}

	bool bIsAttached = false;
	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([&bIsAttached](const TSharedPtr<IInputDevice>& Device)
		{
			bIsAttached |= Device->IsGamepadAttached();
		});
	}
	if (bIsAttached)
	{
		return true;
	}

	//if all of this fails, do a check on the Java side to see if the gamepad is attached
	return AndroidThunkCpp_IsGamepadAttached();
}

extern bool AndroidThunkCpp_IsKeyboardAttached();

bool FAndroidInputInterface::IsKeyboardAttached() const
{
	bool bIsAttached = false;
	if (GenericApplication* App = OwningApplication)
	{
		App->ForEachInputDevice([&bIsAttached](const TSharedPtr<IInputDevice>& Device)
		{
			bIsAttached |= Device->IsKeyboardAttached();
		});
	}
	if (bIsAttached)
	{
		return true;
	}

	return AndroidThunkCpp_IsKeyboardAttached();
}

static FORCEINLINE int32 ConvertToByte(float Value)
{
	int32 Setting = (int32)(Value * 255.0f);
	return Setting < 0 ? 0 : (Setting < 255 ? Setting : 255);
}

extern void AndroidThunkCpp_Vibrate(int32 Intensity, int32 Duration);
extern bool AndroidThunkCpp_SetInputDeviceVibrators(int32 deviceId, int32 leftIntensity, int32 leftDuration, int32 rightIntensity, int32 rightDuration);

void FAndroidInputInterface::UpdateVibeMotors()
{
	// Turn off vibe if not in focus
	bool bActive = CurrentVibeIntensity > 0;
	if (!FAppEventManager::GetInstance()->IsGameInFocus())
	{
		if (bActive)
		{
			AndroidThunkCpp_Vibrate(0, MaxVibeTime);
			CurrentVibeIntensity = 0;
		}
		return;
	}

	// Use largest vibration state as value
	const float MaxLeft = VibeValues.LeftLarge > VibeValues.LeftSmall ? VibeValues.LeftLarge : VibeValues.LeftSmall;
	const float MaxRight = VibeValues.RightLarge > VibeValues.RightSmall ? VibeValues.RightLarge : VibeValues.RightSmall;
	float Value = MaxLeft > MaxRight ? MaxLeft : MaxRight;

	// apply optional threshold for old behavior
	if (GAndroidVibrationThreshold > 0.0f)
	{
		Value = Value < GAndroidVibrationThreshold ? 0.0f : 1.0f;
	}

	int32 Intensity = ConvertToByte(Value);

	// if previously active and overtime, current state is off
	double CurrentTime = FPlatformTime::Seconds();
	bool bOvertime = 1000 * (CurrentTime - LastVibeUpdateTime) >= MaxVibeTime;
	if (bActive && bOvertime)
	{
		CurrentVibeIntensity = 0;
	}

	// update if not already active at same level
	if (CurrentVibeIntensity != Intensity)
	{
		AndroidThunkCpp_Vibrate(Intensity, MaxVibeTime);
		CurrentVibeIntensity = Intensity;
		LastVibeUpdateTime = CurrentTime;
		//FPlatformMisc::LowLevelOutputDebugStringf(TEXT("VibDevice %f: %d"), (float)LastVibeUpdateTime, Intensity);
	}
}

void FAndroidInputInterface::UpdateControllerVibeMotors(int32 DeviceId, ControllerClassType ControllerClass, FAndroidControllerVibeState& State)
{
	// Turn off vibe if not in focus
	bool bActive = State.LeftIntensity > 0 || State.RightIntensity > 0;
	if (!FAppEventManager::GetInstance()->IsGameInFocus())
	{
		if (bActive)
		{
			AndroidThunkCpp_SetInputDeviceVibrators(DeviceId, 0, MaxVibeTime, 0, MaxVibeTime);
			State.LeftIntensity = 0;
			State.RightIntensity = 0;
		}
		return;
	}

	float MaxLeft;
	float MaxRight;

	// Use largest vibration state as value for controller type
	switch (ControllerClass)
	{
		case ControllerClassType::PlaystationWireless:
//			DS4 maybe should use this?  PS5 seems correct with generic
//			MaxLeft = (State.VibeValues.LeftLarge > State.VibeValues.RightLarge ? State.VibeValues.LeftLarge : State.VibeValues.RightLarge);
//			MaxRight = (State.VibeValues.LeftSmall > State.VibeValues.RightSmall ? State.VibeValues.LeftSmall : State.VibeValues.RightSmall);
//			break;

		case ControllerClassType::Generic:
		case ControllerClassType::XBoxWired:
		case ControllerClassType::XBoxWireless:
		default:
			MaxLeft = (State.VibeValues.LeftLarge > State.VibeValues.LeftSmall ? State.VibeValues.LeftLarge : State.VibeValues.LeftSmall);
			MaxRight = (State.VibeValues.RightLarge > State.VibeValues.RightSmall ? State.VibeValues.RightLarge : State.VibeValues.RightSmall);
			break;
	}

	int32 LeftIntensity = ConvertToByte(MaxLeft);
	int32 RightIntensity = ConvertToByte(MaxRight);

	// if previously active and overtime, current state is off
	double CurrentTime = FPlatformTime::Seconds();
	bool bOvertime = 1000 * (CurrentTime - State.LastVibeUpdateTime) >= MaxVibeTime;
	if (bActive && bOvertime)
	{
		State.LeftIntensity = 0;
		State.RightIntensity = 0;
	}

	// update if not already active at same level
	if (State.LeftIntensity != LeftIntensity || State.RightIntensity != RightIntensity)
	{
		AndroidThunkCpp_SetInputDeviceVibrators(DeviceId, LeftIntensity, MaxVibeTime, RightIntensity, MaxVibeTime);
		State.LeftIntensity = LeftIntensity;
		State.RightIntensity = RightIntensity;
		State.LastVibeUpdateTime = CurrentTime;
		//FPlatformMisc::LowLevelOutputDebugStringf(TEXT("VibController %f: %d, %d"), (float)State.LastVibeUpdateTime, LeftIntensity, RightIntensity);
	}
}

void FAndroidInputInterface::QueueTouchInput(const TArray<TouchInput>& InTouchEvents)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputInterface::TouchInputStack.Append(InTouchEvents);
}

void FAndroidInputInterface::QueueGestureInput(jint deviceId, jint gestureType, EGesturePhase phase, jfloat deltaX, jfloat deltaY)
{
	GestureInput Gesture;
	Gesture.DeviceId = static_cast<int32>(deviceId);
	Gesture.GestureType = static_cast<EGestureEvent>(gestureType);
	Gesture.Phase = phase;
	Gesture.Delta = FVector2D(deltaX, deltaY);

	UE_LOGF(LogAndroid, VeryVerbose, "GestureEvent device=%d type=%d phase=%d delta=(%.2f, %.2f)",
		deviceId, gestureType, static_cast<int32>(phase), deltaX, deltaY);

	FScopeLock Lock(&TouchInputCriticalSection);

	GestureInputStack.Add(Gesture);
}

void FAndroidInputInterface::SetPrimaryWindow(const TSharedPtr<FGenericWindow>& InWindow)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	PrimaryWindow = InWindow;
}

FInputDeviceId FAndroidInputInterface::RegisterSurfaceForTouch(const TSharedRef<FAndroidWindow>& Window)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	// Recycle a previously-freed FInputDeviceId when one is available; otherwise allocate a fresh one from the platform mapper.
	FInputDeviceId DeviceId;
	if (FreeSurfaceInputDeviceIds.Num() > 0)
	{
		DeviceId = FreeSurfaceInputDeviceIds.Pop(EAllowShrinking::No);
	}
	else
	{
		DeviceId = IPlatformInputDeviceMapper::Get().AllocateNewInputDeviceId();
	}
	InputMappedSurfaces.Emplace(DeviceId, TWeakPtr<FGenericWindow>(Window));

	FInputDeviceDescriptor RegistryDescriptor;
	RegistryDescriptor.HardwareDeviceHandle = DeviceId;
	RegistryDescriptor.InputDeviceName = InputClassName_DefaultMobileTouch;
	RegistryDescriptor.HardwareDeviceIdentifier = FName(*HardwareDeviceIdentifier_DefaultMobileTouch);
	FInputDeviceRegistry::RegisterDevice(RegistryDescriptor);

	return DeviceId;
}

void FAndroidInputInterface::UnregisterSurface(FInputDeviceId DeviceId)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	InputMappedSurfaces.Remove(DeviceId);
	FInputDeviceRegistry::RemoveDevice(DeviceId);
	FreeSurfaceInputDeviceIds.Add(DeviceId);
}


int32 FAndroidInputInterface::FindControllerId(int32 DeviceId)
{
	if (!bAllowControllers)
	{
		return INDEX_NONE;
	}
	
	// Treat non-positive devices ids special
	if (DeviceId < 1)
		return INDEX_NONE;

	return GameControllerIdMapping.Find(DeviceId);
}

ControllerClassType FAndroidInputInterface::GetControllerClass(int32 ControllerId) const
{
	ControllerClassType Result = ControllerClassType::Generic;

	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidGamepadDeviceMapping* OutDeviceData;
	if (GetInputDeviceByControllerId(ControllerId, nullptr, &OutDeviceData))
	{
		if (OutDeviceData->DeviceConfig.IsValid())
		{
			return OutDeviceData->DeviceConfig.Pin()->ControllerClass;
		}
	}
	
	return Result;
}

// This function can be used to check if a device ID is valid when passing both OutDeviceInfo and OutDeviceData with nullptr
bool FAndroidInputInterface::GetInputDeviceByDeviceId(int32 DeviceId, FAndroidInputDeviceInfo** OutDeviceInfo, FAndroidGamepadDeviceMapping** OutDeviceData)
{
	FAndroidInputDeviceInfo* DeviceInfo = InputDeviceInfoMap.Find(DeviceId);
	if (DeviceInfo == nullptr)
	{
		return false;
	}

	if (OutDeviceInfo != nullptr)
	{
		*OutDeviceInfo = DeviceInfo;
	}

	if ((OutDeviceData != nullptr) && (DeviceInfo->DeviceType == InputDeviceType::GameController))
	{
		FInputDeviceId InputDeviceId = InternalDeviceIdMappings.FindDeviceId(DeviceInfo->Descriptor);
		if (InputDeviceId == INPUTDEVICEID_NONE)
		{
			return false;
		}
		*OutDeviceData = GameControllerDataMap.Find(InputDeviceId);
		if (*OutDeviceData == nullptr)
		{
			return false;
		}
	}

	return true;
}

// This function can be used to check if a controller ID is valid when passing both OutDeviceInfo and OutDeviceData with nullptr
bool FAndroidInputInterface::GetInputDeviceByControllerId(int32 ControllerId, FAndroidInputDeviceInfo** OutDeviceInfo, FAndroidGamepadDeviceMapping** OutDeviceData)
{
	if (GameControllerIdMapping.IsValidIndex(ControllerId))
	{
		return GetInputDeviceByDeviceId(GameControllerIdMapping[ControllerId], OutDeviceInfo, OutDeviceData);
	}
	return false;
}

void FAndroidInputInterface::AddPendingInputDevice(int32 DeviceId, InputDeviceType DeviceType)
{
	if (InputDeviceInfoMap.Contains(DeviceId))
	{
		return; // a changed device will return here, nothing needs to be updated at the native side.
	}

	bool IsGameController = DeviceType == InputDeviceType::GameController;
	// newly connected device is saved for now and will be validated in the next frame
	FAndroidInputDeviceInfo& AddedDeviceInfo = InputDeviceInfoMap.Add(DeviceId);
	AddedDeviceInfo.DeviceState = (AndroidEnableInputDeviceListener && IsGameController) ? MappingState::ToActivate : MappingState::ToValidate;
	AddedDeviceInfo.DeviceType = DeviceType;
	AddedDeviceInfo.DeviceId = DeviceId;

	if (IsGameController)
	{
		int32 UnassignedId = -1;
		for (int32 ControllerId = 0; ControllerId < GameControllerIdMapping.Num(); ++ControllerId)
		{
			int32 MappedDeviceId = GameControllerIdMapping[ControllerId];
			if (MappedDeviceId == DeviceId)
			{
				return;
			}
			if ((UnassignedId == -1) && (!InputDeviceInfoMap.Contains(MappedDeviceId)))
			{
				UnassignedId = ControllerId;
			}
		}

		if (UnassignedId == -1)
		{
			GameControllerIdMapping.Push(DeviceId);
		}
		else
		{
			GameControllerIdMapping[UnassignedId] = DeviceId;
		}
	}
}

void FAndroidInputInterface::RemoveInputDevice(int32 DeviceId)
{
	FAndroidInputDeviceInfo* DeviceInfo = InputDeviceInfoMap.Find(DeviceId);
	if (DeviceInfo == nullptr)
	{
		UE_LOGF(LogAndroid, Error, "Nonexistent input device removed, DeviceId = %d", DeviceId);
		return;
	}

	if (DeviceInfo->DeviceState == MappingState::Valid)
	{
		ExecuteOnGameThread(TEXT("Broadcast the EInputDeviceConnectionState::Disconnected status"),
			[Descriptor = DeviceInfo->Descriptor]()
			{
				// This runs later on the game thread, outside the caller's lock scope. Take the lock
				// again for the InternalDeviceIdMappings change.
				FScopeLock Lock(&TouchInputCriticalSection);
				MapControllerToPlayer(Descriptor, EInputDeviceConnectionState::Disconnected);
			});
	}

	if (DeviceInfo->DeviceType == InputDeviceType::GameController)
	{
		FInputDeviceId InputDeviceId = InternalDeviceIdMappings.FindDeviceId(DeviceInfo->Descriptor);
		if (InputDeviceId != INPUTDEVICEID_NONE)
		{
			// keep the game controller data for future reconnections since the FInputDeviceId won't change
			FAndroidGamepadDeviceMapping* GameControllerData = GameControllerDataMap.Find(InputDeviceId);
			if (GameControllerData != nullptr)
			{
				GameControllerData->ResetRuntimeData();
			}
		}
	}

	InputDeviceInfoMap.Remove(DeviceId);
}

void FAndroidInputInterface::DumpInputDevices()
{
#if UE_BUILD_DEVELOPMENT
	UE_LOGF(LogAndroid, Log, "===== Dump Input Devices =====");

	for (TPair<int32, FAndroidInputDeviceInfo> KVP : InputDeviceInfoMap)
	{
		const FAndroidInputDeviceInfo& Info = KVP.Value;
		FInputDeviceId InputDeviceId = InternalDeviceIdMappings.FindDeviceId(Info.Descriptor);
		IPlatformInputDeviceMapper& DeviceMapper = IPlatformInputDeviceMapper::Get();
		FPlatformUserId UserId = DeviceMapper.GetUserForInputDevice(InputDeviceId);
		UE_LOGF(LogAndroid, Log, "DeviceInfo, DeviceId = %03d, Type = %d, State = %d, IsExternal = %d, InputDeviceId = %02d, UserId = %02d, Name = %ls",
			Info.DeviceId, Info.DeviceType, Info.DeviceState, Info.IsExternal, InputDeviceId.GetId(), UserId.GetInternalId(), *(Info.Name.ToString()));
	}
	
	UE_LOGF(LogAndroid, Log, "---");

	for (TPair<FInputDeviceId, FAndroidGamepadDeviceMapping> KVP : GameControllerDataMap)
	{
		FInputDeviceId InputDeviceId = KVP.Key;
		const FAndroidGamepadDeviceMapping& Data = KVP.Value;
		if (Data.DeviceConfig.IsValid())
		{
			UE_LOGF(LogAndroid, Log, "DeviceData, InputDeviceId = %02d, ControllerClass = %d",
				InputDeviceId.GetId(), Data.DeviceConfig.Pin()->ControllerClass);
		}
	}

	UE_LOGF(LogAndroid, Log, "---");

	for (int32 DeviceId : GameControllerIdMapping)
	{
		UE_LOGF(LogAndroid, Log, "ControllerId, DeviceId = %03d", DeviceId);
	}

	UE_LOGF(LogAndroid, Log, "==============================");
#endif //UE_BUILD_DEVELOPMENT
}

void FAndroidInputInterface::HandleInputDeviceStateEvent(int32 DeviceId, InputDeviceStateEvent StateEvent, InputDeviceType DeviceType)
{
	if (!AndroidEnableInputDeviceListener)
	{
		return;
	}

	FScopeLock Lock(&TouchInputCriticalSection);

	switch (StateEvent)
	{
	case InputDeviceStateEvent::Added:
		// falls through
	case InputDeviceStateEvent::Changed:
		AddPendingInputDevice(DeviceId, DeviceType);
		break;
	case InputDeviceStateEvent::Removed:
		RemoveInputDevice(DeviceId);
		DumpInputDevices();
		break;
	}
}

// Records the toggle so FAndroidMessageInputDevice still sends a press and release that land between two polls.
static void SetControllerButtonState(FAndroidGamepadDeviceMapping& DeviceData, int32 ButtonIndex, bool bButtonDown)
{
	if (DeviceData.NewControllerData.ButtonStates[ButtonIndex] != bButtonDown)
	{
		DeviceData.ButtonToggledSincePoll[ButtonIndex] = true;
	}
	DeviceData.NewControllerData.ButtonStates[ButtonIndex] = bButtonDown;
}

void FAndroidInputInterface::JoystickAxisEvent(int32 DeviceId, int32 AxisId, float AxisValue)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	FAndroidGamepadDeviceMapping* DeviceData = nullptr;
	if (!GetInputDeviceByDeviceId(DeviceId, &DeviceInfo, &DeviceData))
	{
		AddPendingInputDevice(DeviceId, InputDeviceType::GameController);
		return;
	}

	if (AndroidEnableInputDeviceListener && DeviceInfo->DeviceState == MappingState::ToValidate)
	{
		MapControllerToPlayer(DeviceInfo->Descriptor, EInputDeviceConnectionState::Connected);
		DeviceInfo->DeviceState = MappingState::Valid;
		UE_LOGF(LogAndroid, Log, "Gamepad state changed to Valid, DeviceId = %d", DeviceId);
	}

	if (DeviceData == nullptr || !DeviceData->DeviceConfig.IsValid())
	{
		return; // bypass inputs from the device not identified as a game controller
	}

	auto RemapTriggerFunction = [](const float Minimum, const float Value)
	{
		if(Minimum != 0.0f)
		{
			const float AdjustMin = Minimum;
			const float AdjustMax = 1.0f - AdjustMin;
			return FMath::Clamp(Value - AdjustMin, 0.0f, AdjustMax) / AdjustMax;
		}
		return Value;
	};

	DeviceConfig_SPtr DeviceConfigPtr = DeviceData->DeviceConfig.Pin();
	check(DeviceConfigPtr.IsValid());

	// Deal with left stick and triggers (generic)
	switch (AxisId)
	{
		case AMOTION_EVENT_AXIS_X:			DeviceData->NewControllerData.LXAnalog =  AxisValue; return;
		case AMOTION_EVENT_AXIS_Y:			DeviceData->NewControllerData.LYAnalog = -AxisValue; return;
		case AMOTION_EVENT_AXIS_LTRIGGER:
			{
				if (!(DeviceConfigPtr->MapZRZToTriggers || DeviceConfigPtr->MapRXRYToTriggers))
				{
					DeviceData->NewControllerData.LTAnalog = RemapTriggerFunction(DeviceConfigPtr->LTAnalogRangeMinimum, AxisValue);
					return;
				}
			}
		case AMOTION_EVENT_AXIS_RTRIGGER:
			{
				if (!(DeviceConfigPtr->MapZRZToTriggers || DeviceConfigPtr->MapRXRYToTriggers))
				{
					DeviceData->NewControllerData.RTAnalog = RemapTriggerFunction(DeviceConfigPtr->RTAnalogRangeMinimum, AxisValue);
					return;
				}
			}
	}

	// Deal with right stick Z/RZ events
	if (DeviceConfigPtr->RightStickZRZ)
	{
		switch (AxisId)
		{
			case AMOTION_EVENT_AXIS_Z:		DeviceData->NewControllerData.RXAnalog =  AxisValue; return;
			case AMOTION_EVENT_AXIS_RZ:		DeviceData->NewControllerData.RYAnalog = -AxisValue; return;
		}
	}

	// Deal with right stick RX/RY events
	if (DeviceConfigPtr->RightStickRXRY)
	{
		switch (AxisId)
		{
			case AMOTION_EVENT_AXIS_RX:		DeviceData->NewControllerData.RXAnalog =  AxisValue; return;
			case AMOTION_EVENT_AXIS_RY:		DeviceData->NewControllerData.RYAnalog = -AxisValue; return;
		}
	}

	// Deal with Z/RZ mapping to triggers
	if (DeviceConfigPtr->MapZRZToTriggers)
	{
		switch (AxisId)
		{
			case AMOTION_EVENT_AXIS_Z:		DeviceData->NewControllerData.LTAnalog = RemapTriggerFunction(DeviceConfigPtr->LTAnalogRangeMinimum, AxisValue); return;
			case AMOTION_EVENT_AXIS_RZ:		DeviceData->NewControllerData.RTAnalog = RemapTriggerFunction(DeviceConfigPtr->RTAnalogRangeMinimum, AxisValue); return;
		}
	}

	if (DeviceConfigPtr->MapRXRYToTriggers)
	{
		switch (AxisId)
		{
			case AMOTION_EVENT_AXIS_RX:		DeviceData->NewControllerData.LTAnalog = RemapTriggerFunction(DeviceConfigPtr->LTAnalogRangeMinimum, AxisValue); return;
			case AMOTION_EVENT_AXIS_RY:		DeviceData->NewControllerData.RTAnalog = RemapTriggerFunction(DeviceConfigPtr->RTAnalogRangeMinimum, AxisValue); return;
		}
	}

	// Deal with hat (convert to DPAD buttons)
	if (DeviceConfigPtr->SupportsHat)
	{
		// Apply a small dead zone to hats
		const float DeadZone = 0.2f;

		switch (AxisId)
		{
			case AMOTION_EVENT_AXIS_HAT_X:
				// AMOTION_EVENT_AXIS_HAT_X translates to KEYCODE_DPAD_LEFT and AKEYCODE_DPAD_RIGHT
				if (AxisValue > DeadZone)
				{
					SetControllerButtonState(*DeviceData, 14, false);	// DPAD_LEFT released
					SetControllerButtonState(*DeviceData, 15, true);	// DPAD_RIGHT pressed
				}
				else if (AxisValue < -DeadZone)
				{
					SetControllerButtonState(*DeviceData, 14, true);	// DPAD_LEFT pressed
					SetControllerButtonState(*DeviceData, 15, false);	// DPAD_RIGHT released
				}
				else
				{
					SetControllerButtonState(*DeviceData, 14, false);	// DPAD_LEFT released
					SetControllerButtonState(*DeviceData, 15, false);	// DPAD_RIGHT released
				}
				return;
			case AMOTION_EVENT_AXIS_HAT_Y:
				// AMOTION_EVENT_AXIS_HAT_Y translates to KEYCODE_DPAD_UP and AKEYCODE_DPAD_DOWN
				if (AxisValue > DeadZone)
				{
					SetControllerButtonState(*DeviceData, 12, false);	// DPAD_UP released
					SetControllerButtonState(*DeviceData, 13, true);	// DPAD_DOWN pressed
				}
				else if (AxisValue < -DeadZone)
				{
					SetControllerButtonState(*DeviceData, 12, true);	// DPAD_UP pressed
					SetControllerButtonState(*DeviceData, 13, false);	// DPAD_DOWN released
				}
				else
				{
					SetControllerButtonState(*DeviceData, 12, false);	// DPAD_UP released
					SetControllerButtonState(*DeviceData, 13, false);	// DPAD_DOWN released
				}
				return;
		}
	}
}

void FAndroidInputInterface::JoystickButtonEvent(int32 deviceId, int32 buttonId, bool buttonDown)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputDeviceInfo* DeviceInfo = nullptr;
	FAndroidGamepadDeviceMapping* DeviceData = nullptr;
	if (!GetInputDeviceByDeviceId(deviceId, &DeviceInfo, &DeviceData))
	{
		AddPendingInputDevice(deviceId, InputDeviceType::GameController);
		return;
	}

	if (AndroidEnableInputDeviceListener && DeviceInfo->DeviceState == MappingState::ToValidate)
	{
		MapControllerToPlayer(DeviceInfo->Descriptor, EInputDeviceConnectionState::Connected);
		DeviceInfo->DeviceState = MappingState::Valid;
		UE_LOGF(LogAndroid, Log, "Gamepad state changed to Valid, DeviceId = %d", deviceId);
		DumpInputDevices();
	}

	if (DeviceData == nullptr || !DeviceData->DeviceConfig.IsValid())
	{
		return; // bypass inputs from a device not identified as a game controller or without a valid device configuration data
	}

	// Deal with button remapping
	DeviceConfig_SPtr DeviceConfigPtr = DeviceData->DeviceConfig.Pin();
	check(DeviceConfigPtr.IsValid());
	KeyCodeToKeyNameMap_SPtr ButtonMappingPtr = DeviceConfigPtr->ButtonMapping.Pin();
	check(ButtonMappingPtr.IsValid());
	TArray<int32>* KeyNameIndices = ButtonMappingPtr->Find(buttonId);
	if (KeyNameIndices != nullptr)
	{
		for (int32 KeyNameIndex : *KeyNameIndices)
		{
			if ((KeyNameIndex == 16 || KeyNameIndex == 17) && bBlockAndroidKeysOnControllers)
			{
				continue;
			}

			//FPlatformMisc::LowLevelOutputDebugStringf(TEXT("JoystickButtonEvent[%d]: %d"), (int)KeyNameIndex, buttonId);
			SetControllerButtonState(*DeviceData, KeyNameIndex, buttonDown);
		}
	}
	else
	{
		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Found KeyCode without mapping: %d"), buttonId);
	}
}


int32 FAndroidInputInterface::GetAlternateKeyEventForMouse(int32 deviceId, int32 buttonId)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	if (buttonId == 0)
	{
		FAndroidInputDeviceInfo* Info = nullptr;
		FAndroidGamepadDeviceMapping* data = nullptr;
		if (GetInputDeviceByDeviceId(deviceId, &Info, &data))
		{
			ensure(Info); // must always be set if GetInputDeviceByDeviceId returned true
			if (Info->DeviceState == MappingState::Valid &&
				data != nullptr && data->DeviceConfig.IsValid())
			{
				DeviceConfig_SPtr DeviceConfigPtr = data->DeviceConfig.Pin();
				check(DeviceConfigPtr.IsValid());
				if (DeviceConfigPtr->ControllerClass == ControllerClassType::PlaystationWireless)
				{
					return 3002;
				}
			}
		}
	}
	return 0;
}

void FAndroidInputInterface::MouseMoveEvent(int32 deviceId, float absoluteX, float absoluteY, float deltaX, float deltaY)
{
	// for now only deal with one mouse
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputInterface::MouseDataStack.Push(
		MouseData{ MouseEventType::MouseMove, EMouseButtons::Invalid, (int32)absoluteX, (int32)absoluteY, (int32)deltaX, (int32)deltaY, 0.0f });
}

void FAndroidInputInterface::MouseWheelEvent(int32 deviceId, float wheelDelta)
{
	// for now only deal with one mouse
	FScopeLock Lock(&TouchInputCriticalSection);

	FAndroidInputInterface::MouseDataStack.Push(
		MouseData{ MouseEventType::MouseWheel, EMouseButtons::Invalid, 0, 0, 0, 0, wheelDelta });
}

void FAndroidInputInterface::MouseButtonEvent(int32 deviceId, int32 buttonId, bool buttonDown)
{
	// for now only deal with one mouse
	FScopeLock Lock(&TouchInputCriticalSection);

	MouseEventType EventType = buttonDown ? MouseEventType::MouseButtonDown : MouseEventType::MouseButtonUp;
	EMouseButtons::Type UnrealButton = (buttonId == 0) ? EMouseButtons::Left : (buttonId == 1) ? EMouseButtons::Right : EMouseButtons::Middle;
	FAndroidInputInterface::MouseDataStack.Push(
		MouseData{ EventType, UnrealButton, 0, 0, 0, 0, 0.0f });
}

void FAndroidInputInterface::DeferMessage(const FDeferredAndroidMessage& DeferredMessage)
{
	FScopeLock Lock(&TouchInputCriticalSection);

	// The queue can fill while a slow handler runs without the lock. Past the cap drop only key-downs for keys that
	// are already down, so every real press and release is kept. Auto-repeat arrives as plain key-downs, so isRepeat
	// cannot pick the repeats out.
	const int32 KeyId = DeferredMessage.KeyEventData.keyId;
	if (DeferredMessage.messageType == MessageType_KeyDown)
	{
		bool bKeyAlreadyDown = false;
		DeferredKeysDown.Add(KeyId, &bKeyAlreadyDown);
		if (bKeyAlreadyDown && DeferredMessages.Num() >= MAX_DEFERRED_MESSAGE_QUEUE_SIZE)
		{
			DeferredMessageQueueDroppedCount++;
			return;
		}
	}
	else
	{
		DeferredKeysDown.Remove(KeyId);
	}
	DeferredMessages.Add(DeferredMessage);
}

void FAndroidInputInterface::QueueMotionData(const FVector& Tilt, const FVector& RotationRate, const FVector& Gravity, const FVector& Acceleration)
{
	FScopeLock Lock(&TouchInputCriticalSection);
	EDeviceScreenOrientation ScreenOrientation = FPlatformMisc::GetDeviceOrientation();
	FVector TempRotationRate = RotationRate;

	if (AndroidUnifyMotionSpace != 0)
	{
		FVector TempTilt = Tilt;
		FVector TempGravity = Gravity;
		FVector TempAcceleration = Acceleration;

		auto ReorientLandscapeLeft = [](FVector InValue)
		{
			return AndroidUnifyMotionSpace == 1 ? FVector(-InValue.Z, InValue.Y, -InValue.X) : FVector(InValue.Y, -InValue.Z, -InValue.X);
		};

		auto ReorientLandscapeRight = [](FVector InValue)
		{
			return AndroidUnifyMotionSpace == 1 ? FVector(-InValue.Z, -InValue.Y, InValue.X) : FVector(-InValue.Y, -InValue.Z, InValue.X);
		};

		auto ReorientPortrait = [](FVector InValue)
		{
			return AndroidUnifyMotionSpace == 1 ? FVector(-InValue.Z, InValue.X, InValue.Y) : FVector(InValue.X, -InValue.Z, InValue.Y);
		};

		const float ToG = 1.f / 9.8f;

		switch (ScreenOrientation)
		{
			// the x tilt is inverted in LandscapeLeft.
		case EDeviceScreenOrientation::LandscapeLeft:
			TempTilt = -ReorientLandscapeLeft(TempTilt);
			TempRotationRate = -ReorientLandscapeLeft(TempRotationRate);
			TempGravity = ReorientLandscapeLeft(TempGravity) * ToG;
			TempAcceleration = ReorientLandscapeLeft(TempAcceleration) * ToG;
			break;
			// the y tilt is inverted in LandscapeRight.
		case EDeviceScreenOrientation::LandscapeRight:
			TempTilt = -ReorientLandscapeRight(TempTilt);
			TempRotationRate = -ReorientLandscapeRight(TempRotationRate);
			TempGravity = ReorientLandscapeRight(TempGravity) * ToG;
			TempAcceleration = ReorientLandscapeRight(TempAcceleration) * ToG;
			break;
		case EDeviceScreenOrientation::Portrait:
			TempTilt = -ReorientPortrait(TempTilt);
			TempRotationRate = -ReorientPortrait(TempRotationRate);
			TempGravity = ReorientPortrait(TempGravity) * ToG;
			TempAcceleration = ReorientPortrait(TempAcceleration) * ToG;
			break;
		}

		if (AndroidUnifyMotionSpace == 2)
		{
			TempRotationRate = -TempRotationRate;
		}

		FAndroidInputInterface::MotionDataStack.Push(
			MotionData{ TempTilt, TempRotationRate, TempGravity, TempAcceleration });
	}
	else
	{
		switch (ScreenOrientation)
		{
			// the y tilt is inverted in LandscapeLeft.
		case EDeviceScreenOrientation::LandscapeLeft:
			TempRotationRate.Y *= -1.0f;
			break;
			// the x tilt is inverted in LandscapeRight.
		case EDeviceScreenOrientation::LandscapeRight:
			TempRotationRate.X *= -1.0f;
			break;
		}

		FAndroidInputInterface::MotionDataStack.Push(
			MotionData{ Tilt, TempRotationRate, Gravity, Acceleration });
	}
}

#endif
