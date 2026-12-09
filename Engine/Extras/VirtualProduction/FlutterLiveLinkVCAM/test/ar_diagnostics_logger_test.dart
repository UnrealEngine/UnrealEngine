// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'dart:async';

import 'package:flutter_test/flutter_test.dart';
import 'package:live_link_vcam/ar/api/ar_api.g.dart';
import 'package:live_link_vcam/ar/native/session.dart';
import 'package:live_link_vcam/models/net/ar_diagnostics_logger.dart';
import 'package:logging/logging.dart';
import 'package:vector_math/vector_math.dart';

/// Build an [ArFrame] at [timestamp] for a camera sitting at [metres].
ArFrame _frame(double timestamp, Vector3 metres) {
  final transform = Matrix4.compose(metres, Quaternion.identity(), Vector3.all(1));

  return ArFrame(
    cameraTransformData: transform.storage.buffer.asUint8List(),
    timestamp: timestamp,
  );
}

/// Diagnostics with plausible values, so tests can check they reach the log.
final _diagnostics = ArSessionDiagnostics(
  featurePointCount: 214,
  anchorCount: 2,
  worldMappingStatus: ArWorldMappingStatus.extending,
  thermalState: ArThermalState.fair,
  imageWidth: 1920,
  imageHeight: 1440,
  configuredFramesPerSecond: 60,
  ambientIntensity: 312.5,
  ambientColorTemperature: 4820.0,
);

void main() {
  late List<LogRecord> records;
  late StreamSubscription<LogRecord> subscription;

  setUp(() {
    records = [];
    Logger.root.level = Level.ALL;
    subscription = Logger.root.onRecord.listen(records.add);
  });

  tearDown(() => subscription.cancel());

  /// Feed one second of stationary frames at 10Hz, which closes exactly one metrics window.
  void feedOneWindow(ArDiagnosticsLogger logger) {
    for (int i = 0; i <= 10; i++) {
      logger.onFrame(_frame(i * 0.1, Vector3.zero()));
    }
  }

  group('ArDiagnosticsLogger', () {
    test('logs nothing while both toggles are off', () {
      final logger = ArDiagnosticsLogger(bLogSummaries: () => false, bLogFrames: () => false);

      feedOneWindow(logger);

      expect(records, isEmpty);
    });

    test('logs one summary per completed window when summaries are enabled', () {
      final logger = ArDiagnosticsLogger(bLogSummaries: () => true, bLogFrames: () => false);

      feedOneWindow(logger);

      expect(records, hasLength(1));
      expect(records.single.message, contains('fps=10.0'));
      expect(records.single.message, contains('posDeltaMm'));
    });

    test('logs every frame when frame logging is enabled', () {
      final logger = ArDiagnosticsLogger(bLogSummaries: () => false, bLogFrames: () => true);

      feedOneWindow(logger);

      expect(records, hasLength(11));
      expect(records.first.message, contains('t=0.000000'));
    });

    test('includes the latest native diagnostics in the summary line', () {
      final logger = ArDiagnosticsLogger(bLogSummaries: () => true, bLogFrames: () => false);

      logger.onDiagnostics(_diagnostics);
      feedOneWindow(logger);

      final summary = records.last.message;
      expect(summary, contains('featurePoints=214'));
      expect(summary, contains('map=extending'));
      expect(summary, contains('thermal=fair'));
      expect(summary, contains('image=1920x1440'));
      expect(summary, contains('lux=312.5'));
    });

    test('omits light readings from the summary when light estimation is off', () {
      final logger = ArDiagnosticsLogger(bLogSummaries: () => true, bLogFrames: () => false);

      logger.onDiagnostics(ArSessionDiagnostics(
        featurePointCount: 10,
        anchorCount: 0,
        worldMappingStatus: ArWorldMappingStatus.limited,
        thermalState: ArThermalState.nominal,
        imageWidth: 640,
        imageHeight: 480,
        configuredFramesPerSecond: 30,
      ));
      feedOneWindow(logger);

      expect(records.last.message, isNot(contains('lux=')));
    });

    test('logs tracking state changes with the reason ARKit gave', () {
      final logger = ArDiagnosticsLogger(bLogSummaries: () => false, bLogFrames: () => false);

      logger.onTrackingStateChanged(const ArTrackingStateChange(
        state: ArTrackingState.limited,
        reason: ArTrackingStateReason.insufficientFeatures,
      ));

      expect(records, hasLength(1));
      expect(records.single.message, contains('limited'));
      expect(records.single.message, contains('insufficientFeatures'));
    });

    test('logs tracking state changes even when diagnostics logging is off', () {
      final logger = ArDiagnosticsLogger(bLogSummaries: () => false, bLogFrames: () => false);

      logger.onSessionEvent(const ArSessionEventData(
        event: ArSessionEvent.interrupted,
        detail: 'backgrounded',
      ));

      expect(records, hasLength(1));
      expect(records.single.message, contains('interrupted'));
      expect(records.single.message, contains('backgrounded'));
    });

    test('discards a partial window when summary logging is turned off and back on', () {
      bool bEnabled = true;
      final logger = ArDiagnosticsLogger(bLogSummaries: () => bEnabled, bLogFrames: () => false);

      // Half a window at one position, then a long disabled gap, then a full window somewhere else.
      logger.onFrame(_frame(0.0, Vector3.zero()));
      logger.onFrame(_frame(0.5, Vector3.zero()));

      bEnabled = false;
      logger.onFrame(_frame(100.0, Vector3(5, 0, 0)));
      bEnabled = true;

      for (int i = 0; i <= 10; i++) {
        logger.onFrame(_frame(200.0 + i * 0.1, Vector3(5, 0, 0)));
      }

      // The 100-second disabled gap and the 5m jump must not appear in the summary.
      expect(records, hasLength(1));
      expect(records.single.message, contains('maxGapMs=100.0'));
      expect(records.single.message, contains('posRangeMm=0.000'));
    });
  });
}
