// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import ARKit
import Foundation

/** A wrapped ARSession that communicates events to the Flutter AR API. */
class FlutterArSession: IdObject {
  /// How much frame time passes between diagnostics snapshots sent to Flutter.
  private static let diagnosticsInterval: TimeInterval = 1.0

  /// The API used to send messages to Flutter.
  private let api: FlutterArSessionApi

  /// The underlying AR session.
  private var session: ARSession?

  /// The current state of the session's camera tracking.
  private var trackingState: ArTrackingState = ArTrackingState.unavailable

  /// Why the session's camera tracking is in its current state.
  private var trackingStateReason: ArTrackingStateReason = ArTrackingStateReason.none

  /// Frame timestamp at which the last diagnostics snapshot was sent, or nil if none has been sent yet.
  private var lastDiagnosticsTime: TimeInterval?

  /// The frame rate the running configuration was set up with.
  private var configuredFramesPerSecond: Int = 0

  init (api: FlutterArSessionApi) {
    self.api = api
    session = ARSession()

    super.init()

    session!.delegate = self
  }

  /// Run the AR session using the given [options].
  /// Returns a description of the configuration that was actually applied.
  func run(options: ArSessionOptions) -> String {
    let config = FlutterArSession.makeConfiguration(options: options)

    configuredFramesPerSecond = config.videoFormat.framesPerSecond
    lastDiagnosticsTime = nil

    session!.run(config)

    return FlutterArSession.describe(config: config)
  }

  /// Pause the AR session.
  func pause() {
    session!.pause()
  }

  override func dispose() {
    session?.pause()
    session?.delegate = nil
    session = nil
  }

  /// Build an AR configuration from the given [options].
  private static func makeConfiguration(options: ArSessionOptions) -> ARConfiguration {
    let config: ARConfiguration

    if options.bUseWorldTracking {
      // World tracking runs the full computer vision pipeline. We don't want any of its scene understanding
      // features, but it drives the camera at a higher quality than positional tracking does.
      let worldConfig = ARWorldTrackingConfiguration()
      worldConfig.planeDetection = []
      worldConfig.environmentTexturing = .none
      worldConfig.isAutoFocusEnabled = options.bAutoFocusEnabled
      config = worldConfig
    } else {
      // Purely tracking device transform (we don't care about the computer vision features)
      let positionalConfig = ARPositionalTrackingConfiguration()
      positionalConfig.planeDetection = []
      config = positionalConfig
    }

    config.worldAlignment = .gravity
    config.isLightEstimationEnabled = options.bLightEstimationEnabled
    config.providesAudioData = false

    if options.bUseHighestQualityVideoFormat,
       let best = highestQualityVideoFormat(supported: type(of: config).supportedVideoFormats) {
      config.videoFormat = best
    }

    return config
  }

  /// Pick the video format with the most pixels, breaking ties by frame rate.
  /// More pixels give the tracker more features to lock onto, which is what tends to be scarce in a sparse room.
  private static func highestQualityVideoFormat(supported: [ARConfiguration.VideoFormat])
    -> ARConfiguration.VideoFormat? {
    return supported.max { a, b in
      let areaA = a.imageResolution.width * a.imageResolution.height
      let areaB = b.imageResolution.width * b.imageResolution.height

      if areaA != areaB {
        return areaA < areaB
      }

      return a.framesPerSecond < b.framesPerSecond
    }
  }

  /// Describe a [config] for the log, so we can see what the device actually gave us.
  private static func describe(config: ARConfiguration) -> String {
    let resolution = config.videoFormat.imageResolution
    var description = "\(type(of: config))"

    description += " resolution=\(Int(resolution.width))x\(Int(resolution.height))"
    description += " fps=\(config.videoFormat.framesPerSecond)"
    description += " lightEstimation=\(config.isLightEstimationEnabled)"

    if let worldConfig = config as? ARWorldTrackingConfiguration {
      description += " autoFocus=\(worldConfig.isAutoFocusEnabled)"
    }

    return description
  }

  /**
   Update the tracking state based on the state of an AR camera.
   - Parameter newState: The new tracking state.
   */
  private func updateTrackingState(newState: ARCamera.TrackingState) {
    var newTrackingState: ArTrackingState
    var newReason: ArTrackingStateReason = ArTrackingStateReason.none

    switch (newState) {
    case .normal:
      newTrackingState = .normal
      break

    case .limited(let reason):
      newTrackingState = .limited
      newReason = FlutterArSession.trackingStateReason(for: reason)
      break

    default:
      newTrackingState = .unavailable
      break
    }

    // The reason is reported as well as the state, so a move between two limited reasons is also a change worth
    // telling Flutter about.
    if (newTrackingState != trackingState || newReason != trackingStateReason) {
      trackingState = newTrackingState
      trackingStateReason = newReason

      api.callFlutterAsync { flutter in
        try await flutter.onTrackingStateChanged(
          sessionId: self.id,
          state: self.trackingState,
          reason: self.trackingStateReason
        )
      }
    }
  }

  /// Map ARKit's reason for limited tracking onto the shared enum.
  private static func trackingStateReason(for reason: ARCamera.TrackingState.Reason) -> ArTrackingStateReason {
    switch reason {
    case .initializing:
      return .initializing

    case .relocalizing:
      return .relocalizing

    case .excessiveMotion:
      return .excessiveMotion

    case .insufficientFeatures:
      return .insufficientFeatures

    @unknown default:
      return .none
    }
  }

  /// Send a diagnostics snapshot for [frame] if enough frame time has passed since the last one.
  private func reportDiagnosticsIfDue(frame: ARFrame) {
    if let lastTime = lastDiagnosticsTime, frame.timestamp - lastTime < FlutterArSession.diagnosticsInterval {
      return
    }

    lastDiagnosticsTime = frame.timestamp

    let diagnostics = ArSessionDiagnostics(
      featurePointCount: Int64(frame.rawFeaturePoints?.points.count ?? 0),
      anchorCount: Int64(frame.anchors.count),
      worldMappingStatus: FlutterArSession.worldMappingStatus(for: frame.worldMappingStatus),
      thermalState: FlutterArSession.thermalState(for: ProcessInfo.processInfo.thermalState),
      imageWidth: Int64(CVPixelBufferGetWidth(frame.capturedImage)),
      imageHeight: Int64(CVPixelBufferGetHeight(frame.capturedImage)),
      configuredFramesPerSecond: Int64(configuredFramesPerSecond),
      ambientIntensity: frame.lightEstimate.map { Double($0.ambientIntensity) },
      ambientColorTemperature: frame.lightEstimate.map { Double($0.ambientColorTemperature) }
    )

    api.callFlutterAsync { flutter in
      try await flutter.onDiagnostics(sessionId: self.id, diagnostics: diagnostics)
    }
  }

  /// Tell Flutter that [event] occurred, optionally with a [detail] description.
  private func reportSessionEvent(_ event: ArSessionEvent, detail: String? = nil) {
    api.callFlutterAsync { flutter in
      try await flutter.onSessionEvent(sessionId: self.id, event: event, detail: detail)
    }
  }

  /// Map ARKit's world mapping status onto the shared enum.
  private static func worldMappingStatus(for status: ARFrame.WorldMappingStatus) -> ArWorldMappingStatus {
    switch status {
    case .notAvailable:
      return .notAvailable

    case .limited:
      return .limited

    case .extending:
      return .extending

    case .mapped:
      return .mapped

    @unknown default:
      return .notAvailable
    }
  }

  /// Map the OS thermal state onto the shared enum.
  private static func thermalState(for state: ProcessInfo.ThermalState) -> ArThermalState {
    switch state {
    case .nominal:
      return .nominal

    case .fair:
      return .fair

    case .serious:
      return .serious

    case .critical:
      return .critical

    @unknown default:
      return .unknown
    }
  }
}

extension FlutterArSession: ARSessionDelegate {
  func session(_ session: ARSession, cameraDidChangeTrackingState camera: ARCamera) {
    updateTrackingState(newState: camera.trackingState)
  }

  func session(_ session: ARSession, didUpdate frame: ARFrame) {
    updateTrackingState(newState: frame.camera.trackingState)

    reportDiagnosticsIfDue(frame: frame)

    // Frames are forwarded regardless of tracking state. Whether a degraded transform is worth sending to the
    // engine is a decision for Flutter, and the diagnostics need every frame either way.
    Swift.withUnsafeBytes(of: frame.camera.transform) { matrixBytes in
      assert(matrixBytes.baseAddress != nil)

      let data = Data(bytes: matrixBytes.baseAddress!, count: matrixBytes.count)
      let flutterFrame = ArFrame(
        cameraTransformData: FlutterStandardTypedData(bytes: data),
        timestamp: frame.timestamp
      )

      api.callFlutterAsync { flutter in
        try await flutter.onFrame(sessionId: self.id, frame: flutterFrame)
      }
    }
  }

  func session(_ session: ARSession, didFailWithError error: Error) {
    reportSessionEvent(.failed, detail: error.localizedDescription)
  }

  func sessionWasInterrupted(_ session: ARSession) {
    reportSessionEvent(.interrupted)
  }

  func sessionInterruptionEnded(_ session: ARSession) {
    reportSessionEvent(.interruptionEnded)
  }
}
