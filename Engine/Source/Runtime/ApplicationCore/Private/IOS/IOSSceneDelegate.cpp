// Copyright Epic Games, Inc. All Rights Reserved.

#include "IOS/IOSSceneDelegate.h"
#include "IOS/IOSAppDelegate.h"
#include "IOS/IOSView.h"

extern bool GShowSplashScreen;

// UIKit can disconnect a background scene to reclaim memory while the process keeps running (for example with
// background audio), then connect a new scene when the app returns. The engine keeps running across that, so only
// the first connection starts it up. A scene is always backgrounded before it disconnects, so the disconnect itself
// needs no handling.
static bool GHasConnectedScene = false;

@implementation IOSSceneDelegate

@synthesize window = _window;

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)connectionOptions
{
	if (![scene isKindOfClass:[UIWindowScene class]])
	{
		return;
	}

	UIWindowScene* WindowScene = (UIWindowScene*)scene;
	IOSAppDelegate* AppDelegate = [IOSAppDelegate GetDelegate];

	const bool bIsReconnect = GHasConnectedScene;
	GHasConnectedScene = true;

#if !BUILD_EMBEDDED_APP
	if (bIsReconnect)
	{
		// Detach the engine's view controller, which owns the Metal view, from the old window so it can move
		// to the new one
		AppDelegate.Window.rootViewController = nil;
	}
#endif

	self.window = [[UIWindow alloc] initWithWindowScene:WindowScene];
	[self.window makeKeyAndVisible];

	// Mirror the window onto the app delegate so existing engine code paths that read
	// [IOSAppDelegate GetDelegate].Window (notably FAppEntry::PreInit, IOSView, FIOSApplication)
	// keep working without modification.
	AppDelegate.Window = self.window;

#if !PLATFORM_TVOS
	// Not re-seeded on reconnect, so didRotate: and the view's layout pass still see any difference between the
	// new scene's orientation and the one the engine last laid out for.
	if (!bIsReconnect)
	{
		AppDelegate.InterfaceOrientation = [WindowScene interfaceOrientation];
		AppDelegate.bDeviceInPortraitMode = UIInterfaceOrientationIsPortrait(AppDelegate.InterfaceOrientation);
	}
#endif

#if !BUILD_EMBEDDED_APP
	if (bIsReconnect)
	{
		self.window.rootViewController = AppDelegate.IOSController;
	}
	else
	{
		[self StartEngine:AppDelegate];
	}
#endif

	// Forward any URL contexts that arrived as part of the scene connection (cold-launch deep link).
	if (connectionOptions.URLContexts.count > 0)
	{
		[self scene:scene openURLContexts:connectionOptions.URLContexts];
	}

#if WITH_IOS_UNIVERSAL_LINKS
	for (NSUserActivity* Activity in connectionOptions.userActivities)
	{
		[AppDelegate handleContinueUserActivity:Activity];
	}
#endif
}

#if !BUILD_EMBEDDED_APP
- (void)StartEngine:(IOSAppDelegate*)AppDelegate
{
	FAppEntry::PreInit(AppDelegate, [UIApplication sharedApplication]);

#if !PLATFORM_VISIONOS
	UIStoryboard *storyboard = [UIStoryboard storyboardWithName:@"LaunchScreen" bundle:nil];
	if (storyboard != nil)
	{
		AppDelegate.viewController = [storyboard instantiateViewControllerWithIdentifier:@"LaunchScreen"];
		AppDelegate.viewController.view.tag = 200;
		[self.window addSubview:AppDelegate.viewController.view];
		GShowSplashScreen = true;
	}
	else
#endif
	{
		GShowSplashScreen = false;
	}

	AppDelegate.timer = [NSTimer scheduledTimerWithTimeInterval:0.05f target:AppDelegate selector:@selector(timerForSplashScreen) userInfo:nil repeats:YES];

	[AppDelegate StartGameThread];

	AppDelegate.CommandLineParseTimer = [NSTimer scheduledTimerWithTimeInterval:0.01f target:AppDelegate selector:@selector(NoUrlCommandLine) userInfo:nil repeats:NO];
}
#endif

- (void)sceneDidBecomeActive:(UIScene *)scene
{
	[[IOSAppDelegate GetDelegate] handleDidBecomeActive];
}

- (void)sceneWillResignActive:(UIScene *)scene
{
	[[IOSAppDelegate GetDelegate] handleWillResignActive];
}

- (void)sceneWillEnterForeground:(UIScene *)scene
{
	[[IOSAppDelegate GetDelegate] handleWillEnterForeground];
}

- (void)sceneDidEnterBackground:(UIScene *)scene
{
	[[IOSAppDelegate GetDelegate] handleDidEnterBackground];
}

- (void)scene:(UIScene *)scene openURLContexts:(NSSet<UIOpenURLContext *> *)URLContexts
{
	IOSAppDelegate* AppDelegate = [IOSAppDelegate GetDelegate];
	for (UIOpenURLContext* Context in URLContexts)
	{
		[AppDelegate handleOpenURL:Context.URL
				sourceApplication:Context.options.sourceApplication
						annotation:Context.options.annotation];
	}
}

#if WITH_IOS_UNIVERSAL_LINKS
- (void)scene:(UIScene *)scene continueUserActivity:(NSUserActivity *)userActivity
{
	[[IOSAppDelegate GetDelegate] handleContinueUserActivity:userActivity];
}
#endif

@end
