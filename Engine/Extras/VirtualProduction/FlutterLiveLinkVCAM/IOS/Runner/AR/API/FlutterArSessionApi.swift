// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import ARKit
import Foundation

/// Handles messages about FlutterArSessions to and from the Flutter API.
class FlutterArSessionApi: FlutterPluginApi<ArSessionFlutterApi> {
  init(binaryMessenger: FlutterBinaryMessenger) {
    super.init(flutter: ArSessionFlutterApi(binaryMessenger: binaryMessenger))
    
    ArSessionHostApiSetup.setUp(binaryMessenger: binaryMessenger, api: self)
    FlutterArSessionApi.instance = self
  }
  
  deinit {
    if (FlutterArSessionApi.instance === self) {
      FlutterArSessionApi.instance = nil
    }
  }
  
  /// The active singleton instance of this class.
  private(set) static var instance: FlutterArSessionApi?
  
  /// Manager for indexed AR sessions shared with Flutter.
  private let sessionManager = IdObjectManager<FlutterArSession>(debugTypeName: "ARSession")
}


// MARK: Host API
extension FlutterArSessionApi: ArSessionHostApi {
  func initialize() async throws -> ArAvailability {
    return ARPositionalTrackingConfiguration.isSupported ? ArAvailability.available : ArAvailability.notSupported
  }

  func create() async throws -> Int64 {
    return sessionManager.register(newObject: FlutterArSession(
      api: self
    ))
  }

  func dispose(sessionId: Int64) throws {
    sessionManager.unregister(id: sessionId)
  }

  func run(sessionId: Int64, options: ArSessionOptions) async throws -> String {
    return sessionManager.getChecked(id: sessionId).run(options: options)
  }

  func pause(sessionId: Int64) throws {
    sessionManager.getChecked(id: sessionId).pause()
  }

}
