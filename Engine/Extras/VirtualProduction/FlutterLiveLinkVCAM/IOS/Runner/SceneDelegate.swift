// Copyright Epic Games, Inc. All Rights Reserved.

import Flutter
import UIKit

/**
 The UIScene delegate for the app's single window.

 iOS 27 traps at launch if an app hasn't adopted the UIScene lifecycle, so this has to exist and has to be named
 in Info.plist under UIApplicationSceneManifest. FlutterSceneDelegate creates the window and its
 FlutterViewController; there's nothing app-specific to add here. Pigeon API registration happens in
 AppDelegate.didInitializeImplicitFlutterEngine, which runs before the scene connects.
 */
class SceneDelegate: FlutterSceneDelegate {
}
