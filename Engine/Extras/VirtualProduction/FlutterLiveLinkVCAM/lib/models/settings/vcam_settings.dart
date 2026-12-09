// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'package:epic_common/preferences.dart';
import 'package:streaming_shared_preferences/streaming_shared_preferences.dart';

import '../../util/net_utilities.dart';
import '../../util/streaming_preferences_extensions.dart';

/// Holds user settings that impact the state of the live link vcam app.
class VCamSettings {
  VCamSettings(PreferencesBundle preferences)
      : bShowInfoBar = preferences.persistent.getBool('common.showInfoBar', defaultValue: false),
        bDeveloperModeEnabled = preferences.persistent.getBool('common.enableDeveloperMode', defaultValue: false),
        bShowPixelStreamingStats =
            preferences.persistent.getBool('common.showPixelStreamingStats', defaultValue: false),
        maxArUpdatesPerSecond = preferences.persistent.getInt('common.maxArUpdateRate', defaultValue: 0),
        arUpdateSkipChance = preferences.persistent.getInt('common.arUpdateSkipChance', defaultValue: 0),
        bSendTransformsWhileLimited =
            preferences.persistent.getBool('common.sendTransformsWhileLimited', defaultValue: false),
        bUseWorldTracking = preferences.persistent.getBool('common.useWorldTracking', defaultValue: false),
        bArAutoFocusEnabled = preferences.persistent.getBool('common.arAutoFocusEnabled', defaultValue: true),
        bUseHighestQualityVideoFormat =
            preferences.persistent.getBool('common.useHighestQualityVideoFormat', defaultValue: false),
        bLogArDiagnostics = preferences.persistent.getBool('common.logArDiagnostics', defaultValue: false),
        bLogArFrames = preferences.persistent.getBool('common.logArFrames', defaultValue: false),
        lastConnection = preferences.persistent.getEngineConnectionData('common.lastConnection') {
    bDeveloperModeEnabled.listen(_onDeveloperModeChanged);
  }

  /// Whether or not to show the info bar.
  final Preference<bool> bShowInfoBar;

  /// Whether or not developer mode is enabled.
  final Preference<bool> bDeveloperModeEnabled;

  /// Whether or not to show pixel streaming stats.
  final Preference<bool> bShowPixelStreamingStats;

  /// The maximum rate at which to send AR updates to the engine in frames per second.
  final Preference<int> maxArUpdatesPerSecond;

  /// The % chance of skipping each AR update chance.
  final Preference<int> arUpdateSkipChance;

  /// Whether to keep sending transforms to the engine while AR tracking is limited.
  /// When disabled, the engine holds its last good transform until tracking recovers.
  final Preference<bool> bSendTransformsWhileLimited;

  /// Whether to track using world tracking instead of positional tracking. iOS only.
  final Preference<bool> bUseWorldTracking;

  /// Whether the camera may autofocus while tracking. iOS world tracking only.
  final Preference<bool> bArAutoFocusEnabled;

  /// Whether to run the tracking camera at the highest quality format it supports. iOS only.
  final Preference<bool> bUseHighestQualityVideoFormat;

  /// Whether to write a per-second summary of AR tracking quality to the log.
  final Preference<bool> bLogArDiagnostics;

  /// Whether to write every AR camera transform to the log.
  /// This produces a lot of output, so it's meant for short captures that get analysed offline.
  final Preference<bool> bLogArFrames;

  /// Connection data for the last successful engine connection.
  final Preference<EngineConnectionData> lastConnection;

  /// Preferences that change how the native AR session is configured, so changing one needs a session restart.
  List<Preference<bool>> get arConfigurationPreferences => [
        bUseWorldTracking,
        bArAutoFocusEnabled,
        bUseHighestQualityVideoFormat,
        bLogArDiagnostics,
      ];

  /// Called when [bDeveloperModeEnabled] changes.
  void _onDeveloperModeChanged(bool bEnabled) {
    if (bEnabled) {
      return;
    }

    bShowPixelStreamingStats.setValue(bShowPixelStreamingStats.defaultValue);
    maxArUpdatesPerSecond.setValue(maxArUpdatesPerSecond.defaultValue);
    arUpdateSkipChance.setValue(arUpdateSkipChance.defaultValue);
    bSendTransformsWhileLimited.setValue(bSendTransformsWhileLimited.defaultValue);
    bUseWorldTracking.setValue(bUseWorldTracking.defaultValue);
    bArAutoFocusEnabled.setValue(bArAutoFocusEnabled.defaultValue);
    bUseHighestQualityVideoFormat.setValue(bUseHighestQualityVideoFormat.defaultValue);
    bLogArDiagnostics.setValue(bLogArDiagnostics.defaultValue);
    bLogArFrames.setValue(bLogArFrames.defaultValue);
  }
}
