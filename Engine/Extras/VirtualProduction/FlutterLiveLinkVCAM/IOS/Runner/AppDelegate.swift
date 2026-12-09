// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import UIKit
import Flutter
import WebRTC
import SpriteKit

@main
@objc class AppDelegate: FlutterAppDelegate, FlutterImplicitEngineDelegate {
  var peerConnectionApi: FlutterRtcPeerConnectionApi?
  var dataChannelApi: FlutterRtcDataChannelApi?
  var videoViewControllerApi: FlutterRtcVideoViewControllerApi?
  var arSessionApi: FlutterArSessionApi?
  var gamepadApi: FlutterGamepadApi?

  override func application(
    _ application: UIApplication,
    didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?
  ) -> Bool {
    RTCInitializeSSL()

    return super.application(application, didFinishLaunchingWithOptions: launchOptions)
  }

  /**
   Register plugins and the app's Pigeon APIs against the implicit Flutter engine.

   Under the UIScene lifecycle the window and its FlutterViewController don't exist yet when
   didFinishLaunchingWithOptions runs, so registration has to hang off the engine rather than the view
   controller. The engine bridge's application registrar supplies the binary messenger and texture registry
   the APIs used to take from the view controller.
   */
  func didInitializeImplicitFlutterEngine(_ engineBridge: FlutterImplicitEngineBridge) {
    GeneratedPluginRegistrant.register(with: engineBridge.pluginRegistry)

    let binaryMessenger = engineBridge.applicationRegistrar.messenger()
    let textureRegistry = engineBridge.applicationRegistrar.textures()

    peerConnectionApi = FlutterRtcPeerConnectionApi(binaryMessenger: binaryMessenger)
    dataChannelApi = FlutterRtcDataChannelApi(binaryMessenger: binaryMessenger)
    videoViewControllerApi = FlutterRtcVideoViewControllerApi(binaryMessenger: binaryMessenger, textureRegistry: textureRegistry)
    arSessionApi = FlutterArSessionApi(binaryMessenger: binaryMessenger)
    gamepadApi = FlutterGamepadApi(binaryMessenger: binaryMessenger)
  }

  override func applicationWillTerminate(_ application: UIApplication) {
    peerConnectionApi?.disposeAll()
  }
}
