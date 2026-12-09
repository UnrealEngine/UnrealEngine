// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'dart:math';

import 'package:vector_math/vector_math.dart';

/// Summary statistics for a single measured quantity over a window of AR frames.
class ArMetricStats {
  const ArMetricStats({required this.mean, required this.max, required this.stdDev});

  /// Stats for a window in which nothing was measured.
  static const ArMetricStats zero = ArMetricStats(mean: 0, max: 0, stdDev: 0);

  /// The mean of all samples in the window.
  final double mean;

  /// The largest sample in the window.
  final double max;

  /// The population standard deviation of the samples in the window.
  final double stdDev;

  /// Summarize [samples]. Returns [zero] if there are none.
  factory ArMetricStats.fromSamples(List<double> samples) {
    if (samples.isEmpty) {
      return zero;
    }

    final double mean = samples.reduce((a, b) => a + b) / samples.length;
    final double variance =
        samples.map((sample) => (sample - mean) * (sample - mean)).reduce((a, b) => a + b) / samples.length;
    final double largest = samples.reduce((a, b) => a > b ? a : b);

    return ArMetricStats(
      mean: mean,
      max: largest,
      stdDev: sqrt(variance),
    );
  }

  @override
  String toString() => 'mean=${mean.toStringAsFixed(3)} '
      'max=${max.toStringAsFixed(3)} '
      'stdDev=${stdDev.toStringAsFixed(3)}';
}

/// Motion measured across one window of AR frames.
///
/// When the device is stationary every value here should be close to zero, so these numbers quantify how much the
/// ARKit/ARCore solve is moving a camera that isn't actually moving.
class ArTrackingSummary {
  const ArTrackingSummary({
    required this.sampleCount,
    required this.durationSeconds,
    required this.positionDeltaMm,
    required this.rotationDeltaDeg,
    required this.positionRangeMm,
    required this.maxFrameGapMs,
  });

  /// The number of frame-to-frame intervals measured in the window.
  final int sampleCount;

  /// The wall time the window covered, according to the AR framework's frame timestamps.
  final double durationSeconds;

  /// Distance the camera moved between consecutive frames, in millimetres.
  final ArMetricStats positionDeltaMm;

  /// Angle the camera rotated between consecutive frames, in degrees.
  final ArMetricStats rotationDeltaDeg;

  /// Diagonal of the bounding box containing every camera position in the window, in millimetres.
  /// This is the total excursion, which catches slow drift that per-frame deltas are too small to show.
  final double positionRangeMm;

  /// The longest interval between consecutive frames, in milliseconds.
  final double maxFrameGapMs;

  /// Frames per second, derived from the intervals actually observed.
  double get framesPerSecond => durationSeconds > 0 ? sampleCount / durationSeconds : 0;

  @override
  String toString() => 'frames=$sampleCount '
      'fps=${framesPerSecond.toStringAsFixed(1)} '
      'maxGapMs=${maxFrameGapMs.toStringAsFixed(1)} '
      'posDeltaMm[$positionDeltaMm] '
      'rotDeltaDeg[$rotationDeltaDeg] '
      'posRangeMm=${positionRangeMm.toStringAsFixed(3)}';
}

/// Accumulates AR camera transforms and summarizes how much they move over a fixed window.
class ArTrackingMetrics {
  ArTrackingMetrics({this.windowSeconds = 1.0});

  /// How much frame time each summary covers.
  final double windowSeconds;

  /// Frame timestamp at which the current window started.
  double? _windowStart;

  /// Timestamp of the most recent sample.
  double _lastTimestamp = 0;

  /// Camera position of the most recent sample, in metres.
  Vector3 _lastPosition = Vector3.zero();

  /// Camera rotation of the most recent sample.
  Quaternion _lastRotation = Quaternion.identity();

  /// Per-frame position deltas in the current window, in millimetres.
  final List<double> _positionDeltasMm = [];

  /// Per-frame rotation deltas in the current window, in degrees.
  final List<double> _rotationDeltasDeg = [];

  /// The longest gap between frames in the current window, in milliseconds.
  double _maxFrameGapMs = 0;

  /// Componentwise minimum and maximum camera position in the current window, in metres.
  late Vector3 _positionMin;
  late Vector3 _positionMax;

  /// Record a camera [transform] reported by the AR framework at frame [timestamp] (in seconds).
  ///
  /// Returns a summary when this sample closes the current window, otherwise null.
  ArTrackingSummary? addSample(double timestamp, Matrix4 transform) {
    final Vector3 position = transform.getTranslation();
    final Quaternion rotation = Quaternion.fromRotation(transform.getRotation());

    if (_windowStart == null) {
      _startWindow(timestamp, position, rotation);
      return null;
    }

    _positionDeltasMm.add(position.distanceTo(_lastPosition) * 1000);
    _rotationDeltasDeg.add(_angleBetweenDegrees(_lastRotation, rotation));
    _maxFrameGapMs = max(_maxFrameGapMs, (timestamp - _lastTimestamp) * 1000);

    Vector3.min(_positionMin, position, _positionMin);
    Vector3.max(_positionMax, position, _positionMax);

    _lastTimestamp = timestamp;
    _lastPosition = position;
    _lastRotation = rotation;

    if (timestamp - _windowStart! < windowSeconds) {
      return null;
    }

    final summary = ArTrackingSummary(
      sampleCount: _positionDeltasMm.length,
      durationSeconds: timestamp - _windowStart!,
      positionDeltaMm: ArMetricStats.fromSamples(_positionDeltasMm),
      rotationDeltaDeg: ArMetricStats.fromSamples(_rotationDeltasDeg),
      positionRangeMm: (_positionMax - _positionMin).length * 1000,
      maxFrameGapMs: _maxFrameGapMs,
    );

    _startWindow(timestamp, position, rotation);

    return summary;
  }

  /// Discard any partial window, e.g. because tracking was lost.
  void reset() {
    _windowStart = null;
    _positionDeltasMm.clear();
    _rotationDeltasDeg.clear();
    _maxFrameGapMs = 0;
  }

  /// Begin a new window anchored on the sample described by [timestamp], [position] and [rotation].
  void _startWindow(double timestamp, Vector3 position, Quaternion rotation) {
    _windowStart = timestamp;
    _lastTimestamp = timestamp;
    _lastPosition = position;
    _lastRotation = rotation;

    _positionDeltasMm.clear();
    _rotationDeltasDeg.clear();
    _maxFrameGapMs = 0;

    _positionMin = position.clone();
    _positionMax = position.clone();
  }

  /// The angle in degrees between rotations [a] and [b].
  static double _angleBetweenDegrees(Quaternion a, Quaternion b) {
    // q and -q describe the same rotation, so the absolute value keeps the result in [0, 180].
    final double dot = (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w).abs().clamp(0.0, 1.0);
    return 2 * acos(dot) * 180 / pi;
  }
}
