// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if PLATFORM_IOS

#include "Containers/UnrealString.h"

#pragma push_macro("FVector")
#define FVector FVectorWorkaround

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#undef FVector

#pragma pop_macro("FVector")

// ApplicationCore expects the Launch module, which this program doesn't use, to define these; no default arguments (unity builds).
FString GSavedCommandLine;

@class IOSAppDelegate;
@class UIApplication;

namespace FAppEntry
{
	void PlatformInit() {}
	void PreInit(IOSAppDelegate* AppDelegate, UIApplication* Application) {}
	void Init() {}
	void Tick() {}
	void SuspendTick() {}
	void ResumeAudioContext() {}
	void ResetAudioContextResumeTime() {}
	void Shutdown() {}
	void Suspend(bool bIsInterrupt) {}
	void Resume(bool bIsInterrupt) {}
	void RestartAudio() {}
	void IncrementAudioSuspendCounters() {}
	void DecrementAudioSuspendCounters() {}

	bool IsStartupMoviePlaying() { return false; }

	bool gAppLaunchedWithLocalNotification;
	FString gLaunchLocalNotificationActivationEvent;
	int32 gLaunchLocalNotificationFireDate;
}

// VerseTestScriptCmd's INT32_MAIN_INT32_ARGC_TCHAR_ARGV, renamed on IOS.
int32 VerseTestScriptCmdMain(int32 ArgC, ANSICHAR* ArgV[]);

static int VerseTestScriptCmdArgC;
static char** VerseTestScriptCmdArgV;

// iOS kills an app that doesn't finish launching within 20 seconds, so the program runs on its own thread after UIKit's
// launch, as the engine runs its game thread.
@interface VerseTestScriptCmdAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation VerseTestScriptCmdAppDelegate

- (BOOL)application:(UIApplication*)Application didFinishLaunchingWithOptions:(NSDictionary*)LaunchOptions
{
	NSThread* WorkThread = [[NSThread alloc] initWithBlock:^{
		@autoreleasepool
		{
			int Result = VerseTestScriptCmdMain(VerseTestScriptCmdArgC, VerseTestScriptCmdArgV);
			dispatch_async(dispatch_get_main_queue(), ^{ exit(Result); });
		}
	}];
	// The engine game thread's stack size outside Shipping and Test.
	[WorkThread setStackSize:16 * 1024 * 1024];
	// Auto-lock would suspend the app mid-batch.
	Application.idleTimerDisabled = YES;
	[WorkThread start];
	return YES;
}

// If Info.plist has a scene manifest, connect the scene without the engine's scene delegate, which needs the engine's app delegate.
- (UISceneConfiguration*)application:(UIApplication*)Application configurationForConnectingSceneSession:(UISceneSession*)Session options:(UISceneConnectionOptions*)Options
{
	return [UISceneConfiguration configurationWithName:nil sessionRole:Session.role];
}

@end

int main(int ArgC, char* ArgV[])
{
	VerseTestScriptCmdArgC = ArgC;
	VerseTestScriptCmdArgV = ArgV;
	@autoreleasepool
	{
		return UIApplicationMain(ArgC, ArgV, nil, NSStringFromClass([VerseTestScriptCmdAppDelegate class]));
	}
}

#endif // PLATFORM_IOS
