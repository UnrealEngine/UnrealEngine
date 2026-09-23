// ignore: unused_import
import 'package:intl/intl.dart' as intl;

import 'app_localizations.dart';

// ignore_for_file: type=lint

/// The translations for English (`en`).
class AppLocalizationsEn extends AppLocalizations {
  AppLocalizationsEn([String locale = 'en']) : super(locale);

  @override
  String get appTitle => 'Unreal VCam';

  @override
  String get arWarningDismissLabel => 'Dismiss';

  @override
  String get arNotControlledOverlayMessage =>
      'Another device is currently in control of the camera. To control the camera with this device, disconnect the other device.';

  @override
  String get arNotControlledOverlayTitle => 'AR control disabled.';

  @override
  String get arUnavailableOverlayMessage =>
      'Make sure your camera is unobstructed, then try slowly moving your device.';

  @override
  String get arUnavailableOverlayTitle => 'AR tracking unavailable.';

  @override
  String get cameraPermissionMessage =>
      'A camera is required to use Unreal VCam. Please allow camera access in the app settings.';

  @override
  String get copyrightNotice => '© 2024 Epic Games, Inc.\nAll rights reserved.';

  @override
  String get hidePixelStreamingStatsLabel => 'Hide Pixel Streaming Stats';

  @override
  String get hintIpAddress => 'IP Address';

  @override
  String get hintNetworkPort => 'Port';

  @override
  String get manualConnectPortTip =>
      'Default ports are <b>80</b> for Windows and Mac, and <b>8080</b> for Linux.';

  @override
  String get remoteKeyboardInputModalTitle => 'Enter the value';

  @override
  String get reconnectTitle => 'Connection Lost';

  @override
  String get reconnectMessage => 'Reconnecting to Unreal Engine...';

  @override
  String get reconnectFailedTitle => 'Failed to Reconnect';

  @override
  String reconnectFailedMessage(Object address) {
    return 'Unable to reconnect to <b>$address</b>, please check the IP address and network status of the Unreal Engine instance and try again.';
  }

  @override
  String get settingsAboutButtonLabel => 'About';

  @override
  String get settingsButtonTooltip => 'Settings';

  @override
  String get settingsDeveloperTitle => 'Developer Settings';

  @override
  String get settingsDeveloperModeDisableLabel => 'Disable Developer Mode';

  @override
  String get settingsDeveloperModeEnableDialogTitle => 'Enable Developer Mode?';

  @override
  String get settingsDeveloperModeEnableDialogBody =>
      'Developer Mode is intended for VCAM developers to debug the app. Some settings in this menu may cause unexpected behavior.\n\nDo you want to enable Developer Mode?';

  @override
  String get settingsDeveloperModeEnableLabel => 'Enable Developer Mode';

  @override
  String get settingsDeveloperMaxArUpdateRateLabel =>
      'Max AR Updates Per Second';

  @override
  String get settingsDeveloperSkipArUpdateChance => 'AR Update Skip Chance (%)';

  @override
  String get settingsDeveloperSendTransformsWhileLimitedLabel =>
      'Send Transforms While Tracking Limited';

  @override
  String get settingsDeveloperUseWorldTrackingLabel => 'Use World Tracking';

  @override
  String get settingsDeveloperArAutoFocusLabel => 'Camera Auto Focus';

  @override
  String get settingsDeveloperHighQualityVideoFormatLabel =>
      'High Quality Tracking Camera';

  @override
  String get settingsDeveloperLogArDiagnosticsLabel => 'Log AR Diagnostics';

  @override
  String get settingsDeveloperLogArFramesLabel => 'Log Every AR Frame';

  @override
  String get settingsDialogApplicationLogLabel => 'Application Log';

  @override
  String get settingsDialogDisconnectButtonLabel => 'Disconnect';

  @override
  String get settingsDialogTitle => 'Settings';

  @override
  String get settingsGenericEnabled => 'Enabled';

  @override
  String get settingsGenericDisabled => 'Disabled';

  @override
  String get settingsHelpButtonLabel => 'Help';

  @override
  String get settingsHideInfoBarLabel => 'Hide Info Bar';

  @override
  String get settingsLogTitle => 'Application Log';

  @override
  String get settingsPrivacyPolicyLabel => 'Privacy Policy';

  @override
  String get settingsShowInfoBarLabel => 'Show Info Bar';

  @override
  String get showPixelStreamingStatsLabel => 'Show Pixel Streaming Stats';

  @override
  String get statGraphNoDataLabel => 'No Data';

  @override
  String get statGraphTitleBitrate => 'Bitrate (Mbps)';

  @override
  String get statGraphTitleDecodeFrameRate => 'Decode FPS';

  @override
  String get statGraphTitleDecodeTime => 'Decode Time (ms)';

  @override
  String get statGraphTitleFirCount => 'FIR Count';

  @override
  String get statGraphTitleFrameRate => 'FPS';

  @override
  String get statGraphTitleFramesDropped => 'Frames Dropped';

  @override
  String get statGraphTitleFramesReceived => 'Frames Received';

  @override
  String get statGraphTitleFreezeCount => 'Freeze Count';

  @override
  String get statGraphTitleFreezeDuration => 'Total Freeze Dur. (s)';

  @override
  String get statGraphTitleInterFrameDelay => 'Inter-frame Delay (ms)';

  @override
  String get statGraphTitleJitter => 'Jitter';

  @override
  String get statGraphTitleJitterBufferDelay => 'Jitter Buffer Delay (ms)';

  @override
  String get statGraphTitleKeyframesDecoded => 'Keyframes Decoded';

  @override
  String get statGraphTitleMultiPacketFrames => 'Multi-packet Frames';

  @override
  String get statGraphTitleNackCount => 'Nack Count';

  @override
  String get statGraphTitlePacketsLost => 'Packets Lost';

  @override
  String get statGraphTitlePacketsReceived => 'Packets Received';

  @override
  String get statGraphTitlePictureLossCount => 'Picture Loss Count';

  @override
  String get statGraphTitleProcessingDelay => 'Processing Delay (ms)';

  @override
  String get streamPickerModalTitle => 'Select Stream';
}
