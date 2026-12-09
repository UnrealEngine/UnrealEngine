// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'package:logging/logging.dart';
import 'package:vector_math/vector_math.dart';

import '../../ar/api/ar_api.g.dart';
import '../../ar/native/session.dart';
import '../../ar/util/ar_extension.dart';
import '../../ar/util/ar_tracking_metrics.dart';

final _log = Logger('ArDiagnostics');

/// Writes AR tracking quality information to the app log so it can be shared from the settings menu.
///
/// The per-second summary is the useful signal: with the device stationary every motion figure should be close to
/// zero, so whatever it actually reports is the noise floor of the tracking solve.
class ArDiagnosticsLogger {
  ArDiagnosticsLogger({required this.bLogSummaries, required this.bLogFrames});

  /// Whether to write the per-second tracking summary.
  final bool Function() bLogSummaries;

  /// Whether to write a line for every frame.
  final bool Function() bLogFrames;

  /// Accumulates frames into per-second summaries.
  final ArTrackingMetrics _metrics = ArTrackingMetrics();

  /// The most recent snapshot from the native session, or null if none has arrived yet.
  ArSessionDiagnostics? _diagnostics;

  /// The most recent tracking state reported by the native session.
  ArTrackingStateChange _trackingState = const ArTrackingStateChange(
    state: ArTrackingState.unavailable,
    reason: ArTrackingStateReason.none,
  );

  /// Record an AR [frame].
  void onFrame(ArFrame frame) {
    if (bLogFrames()) {
      _logFrame(frame);
    }

    if (!bLogSummaries()) {
      // Drop any partial window so that re-enabling doesn't report a gap spanning the disabled period.
      _metrics.reset();
      return;
    }

    final ArTrackingSummary? summary = _metrics.addSample(frame.timestamp, frame.cameraTransform);
    if (summary != null) {
      _log.info('tracking: $summary | ${_describeState()}');
    }
  }

  /// Record a snapshot of the native session's internal state.
  void onDiagnostics(ArSessionDiagnostics diagnostics) {
    _diagnostics = diagnostics;
  }

  /// Record a [change] in the camera tracking state.
  void onTrackingStateChanged(ArTrackingStateChange change) {
    _trackingState = change;
    _log.info('tracking state changed: $change');
  }

  /// Record a notable [event] in the session's lifetime.
  void onSessionEvent(ArSessionEventData event) {
    _log.warning('session event: $event');
  }

  /// Record the configuration the native session applied.
  void onSessionConfigured(String description) {
    _log.info('session configured: $description');
  }

  /// Write a single frame's raw pose.
  void _logFrame(ArFrame frame) {
    final Matrix4 transform = frame.cameraTransform;
    final Vector3 position = transform.getTranslation();
    final Quaternion rotation = Quaternion.fromRotation(transform.getRotation());

    _log.finer('frame: t=${frame.timestamp.toStringAsFixed(6)} '
        'pos=(${position.x.toStringAsFixed(6)},${position.y.toStringAsFixed(6)},${position.z.toStringAsFixed(6)}) '
        'rot=(${rotation.x.toStringAsFixed(6)},${rotation.y.toStringAsFixed(6)},'
        '${rotation.z.toStringAsFixed(6)},${rotation.w.toStringAsFixed(6)})');
  }

  /// Describe the tracking state and the latest native snapshot for the tail of a summary line.
  String _describeState() {
    final buffer = StringBuffer('state=$_trackingState');

    final ArSessionDiagnostics? diagnostics = _diagnostics;
    if (diagnostics == null) {
      return buffer.toString();
    }

    buffer.write(' featurePoints=${diagnostics.featurePointCount}');
    buffer.write(' anchors=${diagnostics.anchorCount}');
    buffer.write(' map=${diagnostics.worldMappingStatus.name}');
    buffer.write(' thermal=${diagnostics.thermalState.name}');
    buffer.write(' image=${diagnostics.imageWidth}x${diagnostics.imageHeight}');
    buffer.write(' configFps=${diagnostics.configuredFramesPerSecond}');

    final double? intensity = diagnostics.ambientIntensity;
    if (intensity != null) {
      buffer.write(' lux=${intensity.toStringAsFixed(1)}');
    }

    final double? temperature = diagnostics.ambientColorTemperature;
    if (temperature != null) {
      buffer.write(' kelvin=${temperature.toStringAsFixed(0)}');
    }

    return buffer.toString();
  }
}
