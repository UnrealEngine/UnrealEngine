// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'dart:math';

import 'package:flutter_test/flutter_test.dart';
import 'package:live_link_vcam/ar/util/ar_tracking_metrics.dart';
import 'package:vector_math/vector_math.dart';

/// Build a camera transform at [metres] with no rotation.
Matrix4 _translated(Vector3 metres) => Matrix4.compose(metres, Quaternion.identity(), Vector3.all(1));

/// Build a camera transform rotated [degrees] about the Y axis, at the origin.
Matrix4 _rotatedY(double degrees) => Matrix4.compose(
      Vector3.zero(),
      Quaternion.axisAngle(Vector3(0, 1, 0), degrees * pi / 180),
      Vector3.all(1),
    );

void main() {
  group('ArTrackingMetrics', () {
    late ArTrackingMetrics metrics;

    setUp(() => metrics = ArTrackingMetrics(windowSeconds: 1.0));

    test('produces no summary before the window has elapsed', () {
      for (double t = 0.0; t < 1.0; t += 0.1) {
        expect(metrics.addSample(t, _translated(Vector3.zero())), isNull);
      }
    });

    test('produces a summary on the sample that closes the window', () {
      ArTrackingSummary? summary;
      for (int i = 0; i <= 10; i++) {
        summary = metrics.addSample(i * 0.1, _translated(Vector3.zero()));
      }

      expect(summary, isNotNull);
      expect(summary!.durationSeconds, closeTo(1.0, 1e-9));
      expect(summary.sampleCount, 10);
    });

    test('reports near-zero motion for a perfectly static camera', () {
      ArTrackingSummary? summary;
      for (int i = 0; i <= 10; i++) {
        summary = metrics.addSample(i * 0.1, _translated(Vector3.zero()));
      }

      expect(summary!.positionDeltaMm.mean, closeTo(0.0, 1e-9));
      expect(summary.positionDeltaMm.max, closeTo(0.0, 1e-9));
      expect(summary.rotationDeltaDeg.max, closeTo(0.0, 1e-6));
      expect(summary.positionRangeMm, closeTo(0.0, 1e-9));
    });

    test('converts a constant per-frame translation to millimetres', () {
      // Move 2mm along X every sample.
      ArTrackingSummary? summary;
      for (int i = 0; i <= 10; i++) {
        summary = metrics.addSample(i * 0.1, _translated(Vector3(i * 0.002, 0, 0)));
      }

      expect(summary!.positionDeltaMm.mean, closeTo(2.0, 1e-6));
      expect(summary.positionDeltaMm.max, closeTo(2.0, 1e-6));
      expect(summary.positionDeltaMm.stdDev, closeTo(0.0, 1e-6));
    });

    test('reports total excursion across the window, not just per-frame delta', () {
      // Move 2mm per sample in one direction for 10 samples: 20mm of total travel.
      ArTrackingSummary? summary;
      for (int i = 0; i <= 10; i++) {
        summary = metrics.addSample(i * 0.1, _translated(Vector3(i * 0.002, 0, 0)));
      }

      expect(summary!.positionRangeMm, closeTo(20.0, 1e-6));
    });

    test('measures per-frame rotation in degrees', () {
      ArTrackingSummary? summary;
      for (int i = 0; i <= 10; i++) {
        summary = metrics.addSample(i * 0.1, _rotatedY(i * 1.0));
      }

      // Tolerance is 1e-3 rather than 1e-6 because vector_math stores matrices as float32, matching the
      // simd_float4x4 ARKit gives us. That is still three orders of magnitude finer than any jitter we care about.
      expect(summary!.rotationDeltaDeg.mean, closeTo(1.0, 1e-3));
      expect(summary.rotationDeltaDeg.max, closeTo(1.0, 1e-3));
    });

    test('computes standard deviation of alternating deltas', () {
      // Hold position for one sample, then jump 4mm, so deltas alternate 0mm, 4mm:
      // five of each across the window, giving mean 2mm and population stdDev 2mm.
      ArTrackingSummary? summary;
      for (int i = 0; i <= 10; i++) {
        summary = metrics.addSample(i * 0.1, _translated(Vector3((i ~/ 2) * 0.004, 0, 0)));
      }

      expect(summary!.positionDeltaMm.mean, closeTo(2.0, 1e-6));
      expect(summary.positionDeltaMm.stdDev, closeTo(2.0, 1e-6));
    });

    test('reports the largest gap between frame timestamps', () {
      metrics.addSample(0.0, _translated(Vector3.zero()));
      metrics.addSample(0.1, _translated(Vector3.zero()));
      // Gaps of 100ms, 400ms and then 500ms: at 60Hz the last one is ~30 dropped frames.
      metrics.addSample(0.5, _translated(Vector3.zero()));
      final summary = metrics.addSample(1.0, _translated(Vector3.zero()));

      expect(summary!.maxFrameGapMs, closeTo(500.0, 1e-6));
    });

    test('derives frame rate from the intervals actually observed', () {
      // 21 samples across one second yields 20 intervals.
      ArTrackingSummary? summary;
      for (int i = 0; i <= 20; i++) {
        summary = metrics.addSample(i * 0.05, _translated(Vector3.zero()));
      }

      expect(summary!.framesPerSecond, closeTo(20.0, 1e-6));
    });

    test('starts a fresh window after emitting a summary', () {
      for (int i = 0; i <= 10; i++) {
        metrics.addSample(i * 0.1, _translated(Vector3(i * 0.002, 0, 0)));
      }

      // Second window is static, so it must not inherit the first window's motion.
      ArTrackingSummary? summary;
      for (int i = 11; i <= 20; i++) {
        summary = metrics.addSample(i * 0.1, _translated(Vector3(0.02, 0, 0)));
      }

      expect(summary, isNotNull);
      expect(summary!.positionDeltaMm.max, closeTo(0.0, 1e-9));
      expect(summary.positionRangeMm, closeTo(0.0, 1e-9));
    });

    test('counts a single interval when only two frames arrive in the window', () {
      metrics.addSample(0.0, _translated(Vector3.zero()));
      final summary = metrics.addSample(1.0, _translated(Vector3.zero()));

      expect(summary!.sampleCount, 1);
      expect(summary.positionDeltaMm.mean, closeTo(0.0, 1e-9));
      expect(summary.framesPerSecond, closeTo(1.0, 1e-9));
    });

    test('reports a frame rate far below realtime when the session stalls', () {
      metrics.addSample(0.0, _translated(Vector3.zero()));
      final summary = metrics.addSample(5.0, _translated(Vector3.zero()));

      expect(summary!.sampleCount, 1);
      expect(summary.maxFrameGapMs, closeTo(5000.0, 1e-6));
      expect(summary.framesPerSecond, closeTo(0.2, 1e-9));
    });
  });
}
