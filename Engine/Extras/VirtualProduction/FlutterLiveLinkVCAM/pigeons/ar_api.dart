// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'package:pigeon/pigeon.dart';

@ConfigurePigeon(PigeonOptions(
  copyrightHeader: 'pigeons/copyright.txt',
  dartOut: 'lib/ar/api/ar_api.g.dart',
  kotlinOut: 'android/app/src/main/kotlin/com/epicgames/live_link_vcam/ar/api/ARApi.g.kt',
  kotlinOptions: KotlinOptions(errorClassName: 'FlutterArError'),
  swiftOut: 'IOS/Runner/AR/API/ARApi.g.swift',
))

/// Data produced during a single frame in an AR session.
class ArFrame {
  const ArFrame({required this.cameraTransformData, required this.timestamp});

  /// Data for the camera's 4x4 transform matrix.
  final Uint8List cameraTransformData;

  /// The AR framework's timestamp for this frame in seconds.
  /// This comes from the tracking system's own clock, so it measures frame pacing without app-side scheduling noise.
  final double timestamp;
}

/// Possible tracking states for an AR session's camera.
enum ArTrackingState {
  /// Tracking data is available.
  normal,

  /// Tracking data may not be accurate.
  limited,

  /// Tracking data is unavailable.
  unavailable,
}

/// Why an AR session's camera tracking is limited or unavailable.
/// Covers the union of the reasons ARKit and ARCore report; each platform only uses the subset it knows about.
enum ArTrackingStateReason {
  /// No reason was given, which is normal when tracking is working.
  none,

  /// The session is still building its initial map of the world.
  initializing,

  /// The session is re-establishing tracking after an interruption.
  relocalizing,

  /// The device is moving too fast for the camera to track.
  excessiveMotion,

  /// The visible scene has too little detail to track against.
  insufficientFeatures,

  /// The scene is too dark to track against. ARCore only.
  insufficientLight,

  /// The camera is unavailable to this app. ARCore only.
  cameraUnavailable,

  /// Tracking failed for an internal reason. ARCore only.
  badState,
}

/// How complete the AR framework's map of the surrounding world is.
enum ArWorldMappingStatus {
  /// No map is available yet.
  notAvailable,

  /// The map covers too little of the scene to relocalize against.
  limited,

  /// The map is actively growing.
  extending,

  /// The map covers the visible scene.
  mapped,
}

/// The device's thermal pressure. Sustained heat throttles the camera and CPU, which degrades tracking.
enum ArThermalState {
  nominal,
  fair,
  serious,
  critical,
  unknown,
}

/// A notable event in the lifetime of an AR session.
enum ArSessionEvent {
  /// The session stopped receiving camera data, e.g. the app was backgrounded.
  interrupted,

  /// The session started receiving camera data again.
  interruptionEnded,

  /// The session failed and is no longer producing frames.
  failed,
}

/// A periodic snapshot of an AR session's internal state, used to diagnose tracking quality.
class ArSessionDiagnostics {
  const ArSessionDiagnostics({
    required this.featurePointCount,
    required this.anchorCount,
    required this.worldMappingStatus,
    required this.thermalState,
    required this.imageWidth,
    required this.imageHeight,
    required this.configuredFramesPerSecond,
    this.ambientIntensity,
    this.ambientColorTemperature,
  });

  /// How many points the tracker is currently matching against. Low counts mean a featureless scene.
  final int featurePointCount;

  /// How many anchors the session is maintaining.
  final int anchorCount;

  /// How complete the session's map of the world is.
  final ArWorldMappingStatus worldMappingStatus;

  /// The device's current thermal pressure.
  final ArThermalState thermalState;

  /// Width of the camera image the tracker is running on.
  final int imageWidth;

  /// Height of the camera image the tracker is running on.
  final int imageHeight;

  /// The frame rate the session was configured to run at.
  final int configuredFramesPerSecond;

  /// Estimated ambient light, or null when light estimation is disabled.
  /// Units are platform specific: lumens on iOS, relative pixel intensity on Android.
  final double? ambientIntensity;

  /// Estimated ambient colour temperature in kelvin, or null when light estimation is disabled.
  final double? ambientColorTemperature;
}

/// Options controlling how an AR session tracks the device.
/// Options marked iOS only are ignored by the ARCore implementation, which has no equivalent control.
class ArSessionOptions {
  const ArSessionOptions({
    required this.bUseWorldTracking,
    required this.bAutoFocusEnabled,
    required this.bUseHighestQualityVideoFormat,
    required this.bLightEstimationEnabled,
  });

  /// Track using ARWorldTrackingConfiguration rather than ARPositionalTrackingConfiguration. iOS only.
  /// Positional tracking runs the camera at the lowest resolution and frame rate it can, which may make the
  /// solve noisier in sparse rooms.
  final bool bUseWorldTracking;

  /// Allow the camera to autofocus. On iOS this only applies to world tracking.
  /// Autofocus hunting changes the image the tracker sees and can show up as jitter.
  final bool bAutoFocusEnabled;

  /// Select the highest resolution and frame rate video format the configuration supports. iOS only.
  final bool bUseHighestQualityVideoFormat;

  /// Enable light estimation so ambient light can be reported in diagnostics.
  final bool bLightEstimationEnabled;
}

/// Availability of AR features on the device.
enum ArAvailability {
  /// The feature is not available on the user's device.
  notSupported,

  /// The feature may be available on the user's device, but the user declined to install or encountered an error while
  /// doing so.
  notInstalled,

  /// The feature may be available on the user's device, but the user declined camera permission.
  cameraNotPermitted,

  /// The feature is ready to use.
  available,
}

/// API that receives messages about ArSession instances in the host language.
@HostApi()
abstract class ArSessionHostApi {
  /// Request all necessary permissions and/or installation steps for AR functionality.
  /// Must be called before [create].
  /// Completes with the new availability after user agreement completes or fails.
  /// If the platform doesn't require this step, the future completes immediately.
  @async
  ArAvailability initialize();

  /// Create an AR session.
  /// Returns an ID which can be used to refer to the native object in future calls.
  @async
  int create();

  /// Dispose of the AR session with the given [sessionId].
  void dispose(int sessionId);

  /// Run the AR session with the given [sessionId] using the given [options].
  /// It will begin firing delegate events every frame.
  /// Returns a description of the configuration that was actually applied, which may differ from what was
  /// requested if the device doesn't support it.
  @async
  String run(int sessionId, ArSessionOptions options);

  /// Pause the AR session with the given [sessionId].
  /// It will stop processing until [run] is called again.
  void pause(int sessionId);
}

/// API that receives messages about ArSession instances in Flutter.
@FlutterApi()
abstract class ArSessionFlutterApi {
  /// Called when the AR session with the given [sessionId] produces data for a new [frame].
  void onFrame(int sessionId, ArFrame frame);

  /// Called when the camera tracking [state] for AR session with the given [sessionId] changes.
  /// [reason] explains why tracking is not [ArTrackingState.normal], and is [ArTrackingStateReason.none] otherwise.
  void onTrackingStateChanged(int sessionId, ArTrackingState state, ArTrackingStateReason reason);

  /// Called periodically with a snapshot of the internal state of the AR session with the given [sessionId].
  void onDiagnostics(int sessionId, ArSessionDiagnostics diagnostics);

  /// Called when a notable [event] occurs in the AR session with the given [sessionId].
  /// [detail] carries any extra platform-specific description, such as an error message.
  void onSessionEvent(int sessionId, ArSessionEvent event, String? detail);
}
