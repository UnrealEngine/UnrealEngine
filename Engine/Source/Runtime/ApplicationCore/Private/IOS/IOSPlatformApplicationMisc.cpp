// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IOS/IOSPlatformApplicationMisc.h"

#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeTryLock.h"
#include "Modules/ModuleManager.h"

#include "IOS/IOSApplication.h"
#include "IOS/IOSAppDelegate.h"
#include "IOS/IOSView.h"
#include "IOS/IOSInputInterface.h"
#include "IOS/IOSErrorOutputDevice.h"
#include "IOS/IOSFeedbackContext.h"

FIOSApplication* FIOSPlatformApplicationMisc::CachedApplication = nullptr;
FGetGamePadGlyphDelegate FIOSPlatformApplicationMisc::GetGamePadGlyphDelegate;

#if !PLATFORM_TVOS && !PLATFORM_VISIONOS
// Written on the UI thread by CacheViewSizeInPoints, read on the game thread by GetLogicalWindowSize
static FCriticalSection GViewSizeCriticalSection;
static FVector2f GViewSizeInPoints = FVector2f::ZeroVector;
static bool GbViewIsOnIPad = false;
#endif

static TAutoConsoleVariable<int32> CVarPhysicalScreenDensity(
	TEXT("ios.PhysicalScreenDensity"),
	-1,
	TEXT("Physical screen density for this iOS device. Normally this is set by device profile.\n")
	TEXT("-1 = not set by device profile (default)\n")
	TEXT(" 0 = Specified as unknown (eg tvOS)")
	TEXT(">0 = Specified as exact value for device"));

#if !(PLATFORM_TVOS || PLATFORM_VISIONOS)
/** Used when the alert cannot be shown, so it must never answer with an approval the user did not see: the answer is Ok, No or Cancel. */
static EAppReturnType::Type GenericMessageBoxExtFallback(EAppMsgType::Type MsgType, const TCHAR* Text, const TCHAR* Caption)
{
	EAppMsgType::Type FallbackMsgType = MsgType;
	switch (MsgType)
	{
	case EAppMsgType::YesNoYesAll:
		// The generic version has no case for it
		FallbackMsgType = EAppMsgType::YesNo;
		break;
	case EAppMsgType::YesNoYesAllNoAllCancel:
		// The generic version answers Yes for it
		FallbackMsgType = EAppMsgType::YesNoCancel;
		break;
	case EAppMsgType::Ok:
	case EAppMsgType::YesNo:
	case EAppMsgType::OkCancel:
	case EAppMsgType::YesNoCancel:
	case EAppMsgType::CancelRetryContinue:
	case EAppMsgType::YesNoYesAllNoAll:
		break;
	}
	return FGenericPlatformMisc::MessageBoxExt(FallbackMsgType, Text, Caption);
}
#endif

EAppReturnType::Type MessageBoxExtImpl( EAppMsgType::Type MsgType, const TCHAR* Text, const TCHAR* Caption )
{
#if PLATFORM_TVOS || PLATFORM_VISIONOS
	return FGenericPlatformMisc::MessageBoxExt(MsgType, Text, Caption);
#else
	// The alert is shown asynchronously on the main thread while this thread waits for the answer, so waiting on the main thread never ends
	if ([NSThread isMainThread])
	{
		return GenericMessageBoxExtFallback(MsgType, Text, Caption);
	}

	// All callers share AppDelegate.AlertResponse, so only one alert can be in flight at a time.
	// Later callers don't wait for it: an alert that never gets an answer would block every later message box.
	static FCriticalSection MessageBoxCriticalSection;
	FScopeTryLock MessageBoxLock(&MessageBoxCriticalSection);
	if (!MessageBoxLock.IsLocked())
	{
		return GenericMessageBoxExtFallback(MsgType, Text, Caption);
	}

	NSString* CocoaText = (NSString*)FPlatformString::TCHARToCFString(Text);
	NSString* CocoaCaption = (NSString*)FPlatformString::TCHARToCFString(Caption);

	NSMutableArray* StringArray = [NSMutableArray arrayWithCapacity:7];

	[StringArray addObject:CocoaCaption];
	[StringArray addObject:CocoaText];

	// Figured that the order of all of these should be the same as their enum name.
	switch (MsgType)
	{
		case EAppMsgType::YesNo:
			[StringArray addObject:@"Yes"];
			[StringArray addObject:@"No"];
			break;
		case EAppMsgType::OkCancel:
			[StringArray addObject:@"Ok"];
			[StringArray addObject:@"Cancel"];
			break;
		case EAppMsgType::YesNoCancel:
			[StringArray addObject:@"Yes"];
			[StringArray addObject:@"No"];
			[StringArray addObject:@"Cancel"];
			break;
		case EAppMsgType::CancelRetryContinue:
			[StringArray addObject:@"Cancel"];
			[StringArray addObject:@"Retry"];
			[StringArray addObject:@"Continue"];
			break;
		case EAppMsgType::YesNoYesAllNoAll:
			[StringArray addObject:@"Yes"];
			[StringArray addObject:@"No"];
			[StringArray addObject:@"Yes To All"];
			[StringArray addObject:@"No To All"];
			break;
		case EAppMsgType::YesNoYesAllNoAllCancel:
			[StringArray addObject:@"Yes"];
			[StringArray addObject:@"No"];
			[StringArray addObject:@"Yes To All"];
			[StringArray addObject:@"No To All"];
			[StringArray addObject:@"Cancel"];
			break;
		case EAppMsgType::YesNoYesAll:
			[StringArray addObject : @"Yes"];
			[StringArray addObject : @"No"];
			[StringArray addObject : @"Yes To All"];
			break;
		default:
			[StringArray addObject:@"Ok"];
			break;
	}

	IOSAppDelegate* AppDelegate = [IOSAppDelegate GetDelegate];
	
	// reset our response to unset
	AppDelegate.AlertResponse = -1;

	[AppDelegate performSelectorOnMainThread:@selector(ShowAlert:) withObject:StringArray waitUntilDone:NO];

	while (AppDelegate.AlertResponse == -1)
	{
		FPlatformProcess::Sleep(0.1f);
	}

	// ShowAlert sets -2 when the alert was not shown (no view controller, or it cannot present right now)
	if (AppDelegate.AlertResponse == -2)
	{
		CFRelease((CFStringRef)CocoaCaption);
		CFRelease((CFStringRef)CocoaText);
		return GenericMessageBoxExtFallback(MsgType, Text, Caption);
	}

	EAppReturnType::Type Result = (EAppReturnType::Type)AppDelegate.AlertResponse;

	// Need to remap the return type to the correct one, since AlertResponse actually returns a button index.
	switch (MsgType)
	{
	case EAppMsgType::YesNo:
		Result = (Result == EAppReturnType::No ? EAppReturnType::Yes : EAppReturnType::No);
		break;
	case EAppMsgType::OkCancel:
		// return 1 for Ok, 0 for Cancel
		Result = (Result == EAppReturnType::No ? EAppReturnType::Ok : EAppReturnType::Cancel);
		break;
	case EAppMsgType::YesNoCancel:
		// return 0 for Yes, 1 for No, 2 for Cancel
		if(Result == EAppReturnType::No)
		{
			Result = EAppReturnType::Yes;
		}
		else if(Result == EAppReturnType::Yes)
		{
			Result = EAppReturnType::No;
		}
		else
		{
			Result = EAppReturnType::Cancel;
		}
		break;
	case EAppMsgType::CancelRetryContinue:
		// return 0 for Cancel, 1 for Retry, 2 for Continue
		if(Result == EAppReturnType::No)
		{
			Result = EAppReturnType::Cancel;
		}
		else if(Result == EAppReturnType::Yes)
		{
			Result = EAppReturnType::Retry;
		}
		else
		{
			Result = EAppReturnType::Continue;
		}
		break;
	case EAppMsgType::YesNoYesAllNoAll:
		// return 0 for No, 1 for Yes, 2 for YesToAll, 3 for NoToAll
		break;
	case EAppMsgType::YesNoYesAllNoAllCancel:
		// return 0 for No, 1 for Yes, 2 for YesToAll, 3 for NoToAll, 4 for Cancel
		break;
	case EAppMsgType::YesNoYesAll:
		// return 0 for No, 1 for Yes, 2 for YesToAll
		break;
	default:
		Result = EAppReturnType::Ok;
		break;
	}

	CFRelease((CFStringRef)CocoaCaption);
	CFRelease((CFStringRef)CocoaText);

	return Result;
#endif
}

void FIOSPlatformApplicationMisc::LoadPreInitModules()
{
	FModuleManager::Get().LoadModule(TEXT("AudioMixerAudioUnit"));
}

class FFeedbackContext* FIOSPlatformApplicationMisc::GetFeedbackContext()
{
	static FIOSFeedbackContext Singleton;
	return &Singleton;
}

class FOutputDeviceError* FIOSPlatformApplicationMisc::GetErrorOutputDevice()
{
	static FIOSErrorOutputDevice Singleton;
	return &Singleton;
}

GenericApplication* FIOSPlatformApplicationMisc::CreateApplication()
{
	CachedApplication = FIOSApplication::CreateIOSApplication();
	return CachedApplication;
}

bool FIOSPlatformApplicationMisc::IsScreensaverEnabled()
{
	IOSAppDelegate* AppDelegate = [IOSAppDelegate GetDelegate];
	return [AppDelegate IsIdleTimerEnabled];
}

bool FIOSPlatformApplicationMisc::ControlScreensaver(EScreenSaverAction Action)
{
	IOSAppDelegate* AppDelegate = [IOSAppDelegate GetDelegate];
	[AppDelegate EnableIdleTimer : (Action == FGenericPlatformApplicationMisc::Enable)];
	return true;
}

void FIOSPlatformApplicationMisc::SetGamepadsAllowed(bool bAllowed)
{
	if (FIOSInputInterface* InputInterface = (FIOSInputInterface*)CachedApplication->GetInputInterface())
	{
		InputInterface->SetGamepadsAllowed(bAllowed);
	}
}

void FIOSPlatformApplicationMisc::SetGamepadsBlockDeviceFeedback(bool bBlock)
{
	if (FIOSInputInterface* InputInterface = (FIOSInputInterface*)CachedApplication->GetInputInterface())
	{
		InputInterface->SetGamepadsBlockDeviceFeedback(bBlock);
	}
}

void FIOSPlatformApplicationMisc::ResetGamepadAssignments()
{
	UE_LOGF(LogIOS, Warning, "Restting gamepad assignments is not allowed in IOS")
}

void FIOSPlatformApplicationMisc::ResetGamepadAssignmentToController(int32 ControllerId)
{
	
}

bool FIOSPlatformApplicationMisc::IsControllerAssignedToGamepad(int32 ControllerId)
{
	FIOSInputInterface* InputInterface = (FIOSInputInterface*)CachedApplication->GetInputInterface();
	return InputInterface->IsControllerAssignedToGamepad(ControllerId);
}

class UTexture2D* FIOSPlatformApplicationMisc::GetGamepadButtonGlyph(const FGamepadKeyNames::Type& ButtonKey, uint32 ControllerIndex)
{
	if (GetGamePadGlyphDelegate.IsBound())
	{
        return GetGamePadGlyphDelegate.Execute(ButtonKey, ControllerIndex);
	}
	return nullptr;
}

void FIOSPlatformApplicationMisc::EnableMotionData(bool bEnable)
{
	FIOSInputInterface* InputInterface = (FIOSInputInterface*)CachedApplication->GetInputInterface();
	return InputInterface->EnableMotionData(bEnable);
}

bool FIOSPlatformApplicationMisc::IsMotionDataEnabled()
{
	const FIOSInputInterface* InputInterface = (const FIOSInputInterface*)CachedApplication->GetInputInterface();
	return InputInterface->IsMotionDataEnabled();
}

void FIOSPlatformApplicationMisc::ClipboardCopy(const TCHAR* Str)
{
	if (FGenericPlatformApplicationMisc::IsUsingInProcessClipboard())
	{
		FGenericPlatformApplicationMisc::InProcessClipboardCopy(Str);
		return;
	}
#if !PLATFORM_TVOS
	CFStringRef CocoaString = FPlatformString::TCHARToCFString(Str);
	UIPasteboard* Pasteboard = [UIPasteboard generalPasteboard];
	[Pasteboard setString:(NSString*)CocoaString];
#endif
}

void FIOSPlatformApplicationMisc::ClipboardPaste(class FString& Result)
{
	if (FGenericPlatformApplicationMisc::IsUsingInProcessClipboard())
	{
		FGenericPlatformApplicationMisc::InProcessClipboardPaste(Result);
		return;
	}
#if !PLATFORM_TVOS
	UIPasteboard* Pasteboard = [UIPasteboard generalPasteboard];
	NSString* CocoaString = [Pasteboard string];
	if(CocoaString)
	{
		TArray<TCHAR> Ch;
		Ch.AddUninitialized([CocoaString length] + 1);
		FPlatformString::CFStringToTCHAR((CFStringRef)CocoaString, Ch.GetData());
		Result = Ch.GetData();
	}
	else
	{
		Result = TEXT("");
	}
#endif
}

EScreenPhysicalAccuracy FIOSPlatformApplicationMisc::ComputePhysicalScreenDensity(int32& ScreenDensity)
{
	// look up the current scale factor
	double ContentScaleFactor = 0;
	if (const UIView* View = [IOSAppDelegate GetDelegate].IOSView)
	{
		ContentScaleFactor = View.contentScaleFactor;
	}

	// If we have a cvar set by a device profile, return it.
	ScreenDensity = CVarPhysicalScreenDensity.GetValueOnAnyThread();
	if (ScreenDensity == 0)
	{
		return EScreenPhysicalAccuracy::Unknown;
	}
	else if (ScreenDensity > 0)
	{
		if (ContentScaleFactor != 0)
		{
			// The view may not use the full resolution of the screen so we scale the screen density accordingly
			ScreenDensity = FMath::TruncToInt(ScreenDensity / ContentScaleFactor);
		}
		return EScreenPhysicalAccuracy::Truth;
	}

	// If it hasn't been set, assume that the density is a multiple of the 
	// native Content Scaling Factor.  Won't be exact, but should be close enough.
#if PLATFORM_VISIONOS
	const double NativeScale = 1.0;
#else
	const double NativeScale =[[UIScreen mainScreen] scale];
#endif
	ScreenDensity = FMath::TruncToInt(163 * NativeScale);

	if (ContentScaleFactor != 0)
	{
		ScreenDensity = FMath::TruncToInt(ScreenDensity * (ContentScaleFactor / NativeScale));
	}

	return EScreenPhysicalAccuracy::Approximation;
}

EScreenPhysicalAccuracy FIOSPlatformApplicationMisc::ComputePhysicalScreenDimensions(FVector2f& OutScreenDimensions, float& OutScreenSize)
{
#if PLATFORM_VISIONOS
	OutScreenDimensions = FVector2f::ZeroVector;
	OutScreenSize = 0.f;
	return EScreenPhysicalAccuracy::Unknown;
#else
	EScreenPhysicalAccuracy Accuracy = EScreenPhysicalAccuracy::Unknown;
	int32 ScreenDensity = CVarPhysicalScreenDensity.GetValueOnAnyThread();
	if (ScreenDensity > 0)
	{
		Accuracy = EScreenPhysicalAccuracy::Truth;
	}
	else
	{
		UE_LOGF(LogIOS, Warning, "ComputePhysicalScreenDimensions : Approximating ScreenDensity due to CVarPhysicalScreenDensity not set or unknown (%d).", ScreenDensity);

		const double NativeScale = [[UIScreen mainScreen] scale];
		ScreenDensity = FMath::TruncToInt(163 * NativeScale);
		if (ScreenDensity <= 0)
		{
			UE_LOGF(LogIOS, Warning, "ComputePhysicalScreenDimensions : Incorrect ScreenDensity resulting in Unknown ScreenPhysicalAccuracy. ScreenDensity: %d", ScreenDensity);
			return EScreenPhysicalAccuracy::Unknown;
		}

		Accuracy = EScreenPhysicalAccuracy::Approximation;
	}

	CGRect NativeBounds = [[UIScreen mainScreen] nativeBounds];
	const FVector2f NativeResolution = FVector2f((float)NativeBounds.size.width, (float)NativeBounds.size.height);
	OutScreenDimensions = NativeResolution / (float)ScreenDensity;
	OutScreenSize = OutScreenDimensions.Size();

	UE_LOGF(LogIOS, Display, "ComputePhysicalScreenDimensions - NativeResolution: %ls, ScreenDensity: %d, OutScreenDimensions (inches): %ls, OutScreenSize (inches): %f",
		*NativeResolution.ToString(),
		ScreenDensity,
		*OutScreenDimensions.ToString(),
		OutScreenSize);

	return Accuracy;
#endif
}

bool FIOSPlatformApplicationMisc::GetLogicalWindowSize(bool bIncludeUserZoom, FVector2f& OutLogicalSize)
{
	OutLogicalSize = FVector2f::ZeroVector;
#if PLATFORM_VISIONOS || PLATFORM_TVOS
	// tvOS lays out in points too, but a TV is a console-class screen, which has no logical units in this API
	return false;
#else
	FVector2f ViewSizeInPoints;
	bool bIsIPad = false;
	{
		FScopeLock Lock(&GViewSizeCriticalSection);
		ViewSizeInPoints = GViewSizeInPoints;
		bIsIPad = GbViewIsOnIPad;
	}

	if (ViewSizeInPoints.X <= 0.0f || ViewSizeInPoints.Y <= 0.0f)
	{
		// No view yet, or its host has not sized it
		return false;
	}

	// The scales are cached on the UI thread. NativeScale is the pixels per point in use, so it rises under Display Zoom
	// and drops under iPad More Space; ScreenScale is the device's standard factor.
	IOSAppDelegate* AppDelegate = [IOSAppDelegate GetDelegate];
	const double NativeScale = AppDelegate.NativeScale;
	const double ScreenScale = AppDelegate.ScreenScale;
	if (NativeScale <= 0.0 || ScreenScale <= 0.0)
	{
		return false;
	}

	if (!bIncludeUserZoom)
	{
		// Rescale from the zoomed points to the default ones. iPads have no downsampling panels, so ScreenScale is their
		// unzoomed factor. Downsampling iPhones (mini and Plus models) put NativeScale below ScreenScale when unzoomed, so the
		// smaller of the two is the unzoomed factor on iPhone. A zoomed downsampling iPhone is the exception: iOS exposes no
		// unzoomed scale there, so the size can still come out smaller than the default.
		const double UnzoomedScale = bIsIPad ? ScreenScale : FMath::Min(ScreenScale, NativeScale);
		ViewSizeInPoints *= (float)(NativeScale / UnzoomedScale);
	}

	OutLogicalSize = ViewSizeInPoints;
	return true;
#endif
}

void FIOSPlatformApplicationMisc::CacheViewSizeInPoints(const FVector2f& ViewSizeInPoints)
{
#if !PLATFORM_TVOS && !PLATFORM_VISIONOS
	check([NSThread isMainThread]);
	const bool bIsIPad = [[UIDevice currentDevice] userInterfaceIdiom] == UIUserInterfaceIdiomPad;

	FScopeLock Lock(&GViewSizeCriticalSection);
	GViewSizeInPoints = ViewSizeInPoints;
	GbViewIsOnIPad = bIsIPad;
#endif
}

bool FIOSPlatformApplicationMisc::RequiresVirtualKeyboard()
{
	{
		FIOSApplication* IOSApplication = [IOSAppDelegate GetDelegate].IOSApplication;
		FIOSInputInterface* InputInterface = IOSApplication ? IOSApplication->GetIOSInputInterface() : nullptr;
		if (ensure(InputInterface))
		{
			return !InputInterface->IsAnyPhysicalKeyboardConnected();
		}
	}
	
	// Falback to showing the virtual keyboard
	return true;
}
