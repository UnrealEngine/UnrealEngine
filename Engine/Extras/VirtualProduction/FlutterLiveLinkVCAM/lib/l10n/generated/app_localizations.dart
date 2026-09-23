import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:intl/intl.dart' as intl;

import 'app_localizations_en.dart';

// ignore_for_file: type=lint

/// Callers can lookup localized strings with an instance of AppLocalizations
/// returned by `AppLocalizations.of(context)`.
///
/// Applications need to include `AppLocalizations.delegate()` in their app's
/// `localizationDelegates` list, and the locales they support in the app's
/// `supportedLocales` list. For example:
///
/// ```dart
/// import 'generated/app_localizations.dart';
///
/// return MaterialApp(
///   localizationsDelegates: AppLocalizations.localizationsDelegates,
///   supportedLocales: AppLocalizations.supportedLocales,
///   home: MyApplicationHome(),
/// );
/// ```
///
/// ## Update pubspec.yaml
///
/// Please make sure to update your pubspec.yaml to include the following
/// packages:
///
/// ```yaml
/// dependencies:
///   # Internationalization support.
///   flutter_localizations:
///     sdk: flutter
///   intl: any # Use the pinned version from flutter_localizations
///
///   # Rest of dependencies
/// ```
///
/// ## iOS Applications
///
/// iOS applications define key application metadata, including supported
/// locales, in an Info.plist file that is built into the application bundle.
/// To configure the locales supported by your app, you’ll need to edit this
/// file.
///
/// First, open your project’s ios/Runner.xcworkspace Xcode workspace file.
/// Then, in the Project Navigator, open the Info.plist file under the Runner
/// project’s Runner folder.
///
/// Next, select the Information Property List item, select Add Item from the
/// Editor menu, then select Localizations from the pop-up menu.
///
/// Select and expand the newly-created Localizations item then, for each
/// locale your application supports, add a new item and select the locale
/// you wish to add from the pop-up menu in the Value field. This list should
/// be consistent with the languages listed in the AppLocalizations.supportedLocales
/// property.
abstract class AppLocalizations {
  AppLocalizations(String locale)
    : localeName = intl.Intl.canonicalizedLocale(locale.toString());

  final String localeName;

  static AppLocalizations? of(BuildContext context) {
    return Localizations.of<AppLocalizations>(context, AppLocalizations);
  }

  static const LocalizationsDelegate<AppLocalizations> delegate =
      _AppLocalizationsDelegate();

  /// A list of this localizations delegate along with the default localizations
  /// delegates.
  ///
  /// Returns a list of localizations delegates containing this delegate along with
  /// GlobalMaterialLocalizations.delegate, GlobalCupertinoLocalizations.delegate,
  /// and GlobalWidgetsLocalizations.delegate.
  ///
  /// Additional delegates can be added by appending to this list in
  /// MaterialApp. This list does not have to be used at all if a custom list
  /// of delegates is preferred or required.
  static const List<LocalizationsDelegate<dynamic>> localizationsDelegates =
      <LocalizationsDelegate<dynamic>>[
        delegate,
        GlobalMaterialLocalizations.delegate,
        GlobalCupertinoLocalizations.delegate,
        GlobalWidgetsLocalizations.delegate,
      ];

  /// A list of this localizations delegate's supported locales.
  static const List<Locale> supportedLocales = <Locale>[Locale('en')];

  /// Title of the app
  ///
  /// In en, this message translates to:
  /// **'Unreal VCam'**
  String get appTitle;

  /// Label on the button that dismisses the AR warning overlay.
  ///
  /// In en, this message translates to:
  /// **'Dismiss'**
  String get arWarningDismissLabel;

  /// Message shown in an overlay over the video stream when AR tracking is held be a different app.
  ///
  /// In en, this message translates to:
  /// **'Another device is currently in control of the camera. To control the camera with this device, disconnect the other device.'**
  String get arNotControlledOverlayMessage;

  /// Title shown in an overlay over the video stream when AR tracking is held be a different app.
  ///
  /// In en, this message translates to:
  /// **'AR control disabled.'**
  String get arNotControlledOverlayTitle;

  /// Message shown in an overlay over the WebRTC stream when AR tracking is unavailable.
  ///
  /// In en, this message translates to:
  /// **'Make sure your camera is unobstructed, then try slowly moving your device.'**
  String get arUnavailableOverlayMessage;

  /// Title shown in an overlay over the WebRTC stream when AR tracking is unavailable.
  ///
  /// In en, this message translates to:
  /// **'AR tracking unavailable.'**
  String get arUnavailableOverlayTitle;

  /// Text shown when the user needs to give permission for the app to use the device's camera.
  ///
  /// In en, this message translates to:
  /// **'A camera is required to use Unreal VCam. Please allow camera access in the app settings.'**
  String get cameraPermissionMessage;

  /// Copyright notice text shown in the About screen
  ///
  /// In en, this message translates to:
  /// **'© 2024 Epic Games, Inc.\nAll rights reserved.'**
  String get copyrightNotice;

  /// Label for hiding pixel streaming stats in the settings dialog
  ///
  /// In en, this message translates to:
  /// **'Hide Pixel Streaming Stats'**
  String get hidePixelStreamingStatsLabel;

  /// Hint text shown in an input form for an IP address
  ///
  /// In en, this message translates to:
  /// **'IP Address'**
  String get hintIpAddress;

  /// Hint text shown in an input form for a port
  ///
  /// In en, this message translates to:
  /// **'Port'**
  String get hintNetworkPort;

  /// Tip text that indicates the default ports on each operating system.
  ///
  /// In en, this message translates to:
  /// **'Default ports are <b>80</b> for Windows and Mac, and <b>8080</b> for Linux.'**
  String get manualConnectPortTip;

  /// Title for the modal dialog shown when the user is entering remote keyboard input to the engine
  ///
  /// In en, this message translates to:
  /// **'Enter the value'**
  String get remoteKeyboardInputModalTitle;

  /// Title for the dialog shown when automatically reconnecting to the engine
  ///
  /// In en, this message translates to:
  /// **'Connection Lost'**
  String get reconnectTitle;

  /// Message for the dialog shown when automatically reconnecting to the engine
  ///
  /// In en, this message translates to:
  /// **'Reconnecting to Unreal Engine...'**
  String get reconnectMessage;

  /// Title for the dialog shown when we fail to automatically reconnect to the engine
  ///
  /// In en, this message translates to:
  /// **'Failed to Reconnect'**
  String get reconnectFailedTitle;

  /// Message for the dialog shown when we fail to automatically reconnect to the engine
  ///
  /// In en, this message translates to:
  /// **'Unable to reconnect to <b>{address}</b>, please check the IP address and network status of the Unreal Engine instance and try again.'**
  String reconnectFailedMessage(Object address);

  /// Label for about button on settings dialog
  ///
  /// In en, this message translates to:
  /// **'About'**
  String get settingsAboutButtonLabel;

  /// Tooltip for settings button
  ///
  /// In en, this message translates to:
  /// **'Settings'**
  String get settingsButtonTooltip;

  /// Title for developer mode sub-menu
  ///
  /// In en, this message translates to:
  /// **'Developer Settings'**
  String get settingsDeveloperTitle;

  /// Label for settings menu item that disables developer mode
  ///
  /// In en, this message translates to:
  /// **'Disable Developer Mode'**
  String get settingsDeveloperModeDisableLabel;

  /// Title of the modal shown when enabling developer mode
  ///
  /// In en, this message translates to:
  /// **'Enable Developer Mode?'**
  String get settingsDeveloperModeEnableDialogTitle;

  /// Body text of the modal shown when enabling developer mode
  ///
  /// In en, this message translates to:
  /// **'Developer Mode is intended for VCAM developers to debug the app. Some settings in this menu may cause unexpected behavior.\n\nDo you want to enable Developer Mode?'**
  String get settingsDeveloperModeEnableDialogBody;

  /// Label for settings menu item that enables developer mode
  ///
  /// In en, this message translates to:
  /// **'Enable Developer Mode'**
  String get settingsDeveloperModeEnableLabel;

  /// Label for settings menu item that controls the max AR update rate
  ///
  /// In en, this message translates to:
  /// **'Max AR Updates Per Second'**
  String get settingsDeveloperMaxArUpdateRateLabel;

  /// Label for settings menu item that controls the % chance of skipping an AR update
  ///
  /// In en, this message translates to:
  /// **'AR Update Skip Chance (%)'**
  String get settingsDeveloperSkipArUpdateChance;

  /// Label for settings menu item that controls whether transforms are sent while AR tracking is degraded
  ///
  /// In en, this message translates to:
  /// **'Send Transforms While Tracking Limited'**
  String get settingsDeveloperSendTransformsWhileLimitedLabel;

  /// Label for settings menu item that selects world tracking instead of positional tracking
  ///
  /// In en, this message translates to:
  /// **'Use World Tracking'**
  String get settingsDeveloperUseWorldTrackingLabel;

  /// Label for settings menu item that controls whether the tracking camera may auto focus
  ///
  /// In en, this message translates to:
  /// **'Camera Auto Focus'**
  String get settingsDeveloperArAutoFocusLabel;

  /// Label for settings menu item that runs the tracking camera at its highest quality format
  ///
  /// In en, this message translates to:
  /// **'High Quality Tracking Camera'**
  String get settingsDeveloperHighQualityVideoFormatLabel;

  /// Label for settings menu item that enables per-second AR tracking quality logging
  ///
  /// In en, this message translates to:
  /// **'Log AR Diagnostics'**
  String get settingsDeveloperLogArDiagnosticsLabel;

  /// Label for settings menu item that enables logging every AR camera transform
  ///
  /// In en, this message translates to:
  /// **'Log Every AR Frame'**
  String get settingsDeveloperLogArFramesLabel;

  /// Label for the application log item in the settings menu
  ///
  /// In en, this message translates to:
  /// **'Application Log'**
  String get settingsDialogApplicationLogLabel;

  /// Label for the disconnect button in the settings menu
  ///
  /// In en, this message translates to:
  /// **'Disconnect'**
  String get settingsDialogDisconnectButtonLabel;

  /// Title for the modal dialog show when the setting button is clicked on
  ///
  /// In en, this message translates to:
  /// **'Settings'**
  String get settingsDialogTitle;

  /// Generic label for a toggle option that's disabled in the settings
  ///
  /// In en, this message translates to:
  /// **'Enabled'**
  String get settingsGenericEnabled;

  /// Generic label for a toggle option that's enabled in the settings
  ///
  /// In en, this message translates to:
  /// **'Disabled'**
  String get settingsGenericDisabled;

  /// Label for help button on settings dialog
  ///
  /// In en, this message translates to:
  /// **'Help'**
  String get settingsHelpButtonLabel;

  /// Label for hiding info bar in the settings dialog
  ///
  /// In en, this message translates to:
  /// **'Hide Info Bar'**
  String get settingsHideInfoBarLabel;

  /// Title for application log dialog
  ///
  /// In en, this message translates to:
  /// **'Application Log'**
  String get settingsLogTitle;

  /// Label for privacy policy link in the settings dialog
  ///
  /// In en, this message translates to:
  /// **'Privacy Policy'**
  String get settingsPrivacyPolicyLabel;

  /// Label for showing info bar in the settings dialog
  ///
  /// In en, this message translates to:
  /// **'Show Info Bar'**
  String get settingsShowInfoBarLabel;

  /// Label for showing pixel streaming stats in the settings dialog
  ///
  /// In en, this message translates to:
  /// **'Show Pixel Streaming Stats'**
  String get showPixelStreamingStatsLabel;

  /// Label on a WebRTC stat graph when no data is available
  ///
  /// In en, this message translates to:
  /// **'No Data'**
  String get statGraphNoDataLabel;

  /// Title for the WebRTC stat graph displaying bitrate
  ///
  /// In en, this message translates to:
  /// **'Bitrate (Mbps)'**
  String get statGraphTitleBitrate;

  /// Title for the WebRTC stat graph displaying the rate at which frames were decoded
  ///
  /// In en, this message translates to:
  /// **'Decode FPS'**
  String get statGraphTitleDecodeFrameRate;

  /// Title for the WebRTC stat graph displaying the amount of time spend decoding in milliseconds
  ///
  /// In en, this message translates to:
  /// **'Decode Time (ms)'**
  String get statGraphTitleDecodeTime;

  /// Title for the WebRTC stat graph displaying the number of FIR (Full Intra Request) packets received
  ///
  /// In en, this message translates to:
  /// **'FIR Count'**
  String get statGraphTitleFirCount;

  /// Title for the WebRTC stat graph displaying frame rate
  ///
  /// In en, this message translates to:
  /// **'FPS'**
  String get statGraphTitleFrameRate;

  /// Title for the WebRTC stat graph displaying the number of frames dropped
  ///
  /// In en, this message translates to:
  /// **'Frames Dropped'**
  String get statGraphTitleFramesDropped;

  /// Title for the WebRTC stat graph displaying the number of frames received
  ///
  /// In en, this message translates to:
  /// **'Frames Received'**
  String get statGraphTitleFramesReceived;

  /// Title for the WebRTC stat graph displaying the number of times the stream has frozen
  ///
  /// In en, this message translates to:
  /// **'Freeze Count'**
  String get statGraphTitleFreezeCount;

  /// Title for the WebRTC stat graph displaying the total freeze duration in seconds
  ///
  /// In en, this message translates to:
  /// **'Total Freeze Dur. (s)'**
  String get statGraphTitleFreezeDuration;

  /// Title for the WebRTC stat graph displaying the total inter-frame delay in milliseconds
  ///
  /// In en, this message translates to:
  /// **'Inter-frame Delay (ms)'**
  String get statGraphTitleInterFrameDelay;

  /// Title for the WebRTC stat graph displaying the stream jitter
  ///
  /// In en, this message translates to:
  /// **'Jitter'**
  String get statGraphTitleJitter;

  /// Title for the WebRTC stat graph displaying the amount of delay caused by the jitter buffer in milliseconds
  ///
  /// In en, this message translates to:
  /// **'Jitter Buffer Delay (ms)'**
  String get statGraphTitleJitterBufferDelay;

  /// Title for the WebRTC stat graph displaying the number of frames decoded
  ///
  /// In en, this message translates to:
  /// **'Keyframes Decoded'**
  String get statGraphTitleKeyframesDecoded;

  /// Title for the WebRTC stat graph displaying the number of multi-packet frames
  ///
  /// In en, this message translates to:
  /// **'Multi-packet Frames'**
  String get statGraphTitleMultiPacketFrames;

  /// Title for the WebRTC stat graph displaying the number of NACK (Negative ACKnowledgment) packets received
  ///
  /// In en, this message translates to:
  /// **'Nack Count'**
  String get statGraphTitleNackCount;

  /// Title for the WebRTC stat graph displaying the number of packets lost
  ///
  /// In en, this message translates to:
  /// **'Packets Lost'**
  String get statGraphTitlePacketsLost;

  /// Title for the WebRTC stat graph displaying the number of packets received
  ///
  /// In en, this message translates to:
  /// **'Packets Received'**
  String get statGraphTitlePacketsReceived;

  /// Title for the WebRTC stat graph displaying the number of PLI (Picture Loss Indicator) packets received
  ///
  /// In en, this message translates to:
  /// **'Picture Loss Count'**
  String get statGraphTitlePictureLossCount;

  /// Title for the WebRTC stat graph displaying the total processing delay in milliseconds
  ///
  /// In en, this message translates to:
  /// **'Processing Delay (ms)'**
  String get statGraphTitleProcessingDelay;

  /// Title for the modal dialog shown when the user needs to select a VCAM streamer.
  ///
  /// In en, this message translates to:
  /// **'Select Stream'**
  String get streamPickerModalTitle;
}

class _AppLocalizationsDelegate
    extends LocalizationsDelegate<AppLocalizations> {
  const _AppLocalizationsDelegate();

  @override
  Future<AppLocalizations> load(Locale locale) {
    return SynchronousFuture<AppLocalizations>(lookupAppLocalizations(locale));
  }

  @override
  bool isSupported(Locale locale) =>
      <String>['en'].contains(locale.languageCode);

  @override
  bool shouldReload(_AppLocalizationsDelegate old) => false;
}

AppLocalizations lookupAppLocalizations(Locale locale) {
  // Lookup logic when only language code is specified.
  switch (locale.languageCode) {
    case 'en':
      return AppLocalizationsEn();
  }

  throw FlutterError(
    'AppLocalizations.delegate failed to load unsupported locale "$locale". This is likely '
    'an issue with the localizations generation tool. Please file an issue '
    'on GitHub with a reproducible sample app and the gen-l10n configuration '
    'that was used.',
  );
}
