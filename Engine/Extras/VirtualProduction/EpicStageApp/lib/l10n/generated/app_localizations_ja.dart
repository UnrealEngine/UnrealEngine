// ignore: unused_import
import 'package:intl/intl.dart' as intl;

import 'app_localizations.dart';

// ignore_for_file: type=lint

/// The translations for Japanese (`ja`).
class AppLocalizationsJa extends AppLocalizations {
  AppLocalizationsJa([String locale = 'ja']) : super(locale);

  @override
  String get actorNameActor => 'Actor';

  @override
  String get actorNameChromakeyCard => 'Chromakey Card';

  @override
  String get actorNameColorCorrectRegion => 'Color Correct Region';

  @override
  String get actorNameColorCorrectWindow => 'Color Correct Window';

  @override
  String get actorNameDisplayClusterRoot => 'nDisplay Root Actor';

  @override
  String get actorNameFlag => 'Flag';

  @override
  String get actorNameLightCard => 'Light Card';

  @override
  String get actorNamePostProcessVolume => 'Post Process Volume';

  @override
  String get addActorButton => 'Add';

  @override
  String get addColorGradingTargetDefaultName => 'New Color Grading Setting';

  @override
  String get addColorGradingTargetTitle => 'Add Color Grading Setting';

  @override
  String get appTitle => 'Unreal Stage';

  @override
  String get cameraTabCameraPropertiesLabel => 'Camera Settings';

  @override
  String get cameraTabDepthOfFieldCompensationLabel =>
      'Depth of Field Compensation';

  @override
  String get cameraTabDepthOfFieldDistanceToWallLabel => 'Distance to Wall';

  @override
  String get cameraTabDepthOfFieldPropertiesLabel => 'ICVFX Depth of Field';

  @override
  String get cameraTabFocusPropertiesLabel => 'Focus Settings';

  @override
  String get cameraTabFocusRelativeOffsetXLabel => 'Relative Offset X';

  @override
  String get cameraTabFocusRelativeOffsetYLabel => 'Relative Offset Y';

  @override
  String get cameraTabFocusRelativeOffsetZLabel => 'Relative Offset Z';

  @override
  String cameraTabInvalidCineCameraWarning(Object cameraName) {
    return 'Unloaded reference to Cine Camera Actor on $cameraName.\n\nView Application Log for details.';
  }

  @override
  String get cameraTabOpenApplicationLogButtonLabel => 'View Application Log';

  @override
  String get actorReferenceNoneLabel => 'None';

  @override
  String get actorReferenceInvalidLabel => 'Invalid';

  @override
  String get colorComponentAlpha => 'Alpha';

  @override
  String get colorComponentBlue => 'Blue';

  @override
  String get colorComponentGreen => 'Green';

  @override
  String get colorComponentHue => 'Hue';

  @override
  String get colorComponentLuminance => 'Luminance';

  @override
  String get colorComponentRed => 'Red';

  @override
  String get colorComponentSaturation => 'Saturation';

  @override
  String get colorComponentValue => 'Value';

  @override
  String get colorGradingOutlinerAddTargetButtonTooltip => 'Add Entry';

  @override
  String get colorGradingOutlinerDeleteTargetButtonTooltip => 'Delete Entry';

  @override
  String get colorGradingOutlinerRenameTargetButtonTooltip => 'Rename Entry';

  @override
  String get colorGradingOutlinerTargetAllNodes => 'All Nodes';

  @override
  String get colorGradingOutlinerTargetEntireCluster => 'Entire Cluster';

  @override
  String get colorGradingOutlinerTargetListEmptyMessage =>
      'No nDisplay component selected.';

  @override
  String get colorGradingOutlinerTargetListTitleGeneric =>
      'nDisplay Color Grading';

  @override
  String get colorGradingOutlinerTargetListTitlePerNode =>
      'Per-Node Color Grading';

  @override
  String get colorGradingOutlinerTargetListTitlePerViewport =>
      'Per-Viewport Color Grading';

  @override
  String get colorGradingRangeGlobal => 'Global';

  @override
  String get colorGradingRangeHighlights => 'Highlights';

  @override
  String get colorGradingRangeMidtones => 'Midtones';

  @override
  String get colorGradingRangeShadows => 'Shadows';

  @override
  String get colorGradingSubpropertyContrast => 'Contrast';

  @override
  String get colorGradingSubpropertyGain => 'Gain';

  @override
  String get colorGradingSubpropertyGamma => 'Gamma';

  @override
  String get colorGradingSubpropertyOffset => 'Offset';

  @override
  String get colorGradingSubpropertySaturation => 'Saturation';

  @override
  String get colorTabAppearancePropertiesLabel => 'Appearance';

  @override
  String get colorTabOrientationPropertiesLabel => 'Orientation';

  @override
  String get colorTabTransformPropertiesLabel => 'Transform';

  @override
  String get colorWheelColorModeHSV => 'HSV';

  @override
  String get colorWheelColorModeRGB => 'RGB';

  @override
  String get colorWheelShowSliders => 'Show Sliders';

  @override
  String get colorWheelShowWheel => 'Show Color Wheel';

  @override
  String get compressionModeNone => 'None';

  @override
  String get compressionModeZlib => 'zlib';

  @override
  String get connectScreenAllConnectionsPanelEmptyButtonLabel =>
      'New Connection';

  @override
  String get connectScreenAllConnectionsPanelEmptyMessage =>
      'No Unreal Engine connections detected.';

  @override
  String get connectScreenAllConnectionsPanelTitle =>
      'All Unreal Engine Connections';

  @override
  String get connectScreenBeaconFailedMessage =>
      'Unreal Stage is having trouble searching the network for Unreal Engine.\n\nTry using the \"Connect manually\" option.';

  @override
  String connectScreenConnectDialogMessage(Object address) {
    return 'Connecting to $address...';
  }

  @override
  String get connectScreenConnectDialogTitle => 'Connect to Unreal Engine';

  @override
  String get connectScreenConnectionFormTitle => 'New Connection';

  @override
  String connectScreenFailedDialogMessage(Object address) {
    return 'Unable to connect to <b>$address</b>, please check the IP address and network status of the Unreal Engine instance and try again.';
  }

  @override
  String get connectScreenFailedDialogTitle => 'Failed to Connect';

  @override
  String get connectScreenManualConnectionLabel => 'Manual Connection';

  @override
  String get connectScreenMostRecentButtonLabel => 'Most Recent';

  @override
  String get connectScreenNewConnectionButtonLabel => 'Enter IP Address';

  @override
  String get connectScreenNewConnectionButtonTitle =>
      'New Unreal Engine Connection';

  @override
  String get connectScreenPasshphraseModalTitle => 'Remote Control Passphrase';

  @override
  String get connectScreenPassphraseDisconnectErrorMessage =>
      'Disconnected due to invalid passphrase. Please enter the new passphrase.';

  @override
  String get connectScreenPassphraseIncorrectErrorMessage =>
      'Invalid passphrase. Please try again.';

  @override
  String get connectScreenQuickConnectPanelTitle => 'Quick Connect';

  @override
  String get connectScreenRootActorDialogMessage =>
      'The current scene contains multiple nDisplay Root Actors. Please select one to control.';

  @override
  String get connectScreenRootActorDialogTitle => 'Select nDisplay Root Actor';

  @override
  String get detailsTabEmptyMessage => 'Select an object to view details.';

  @override
  String get detailsTabMixedActorsMessage =>
      'A mix of actor types are selected. Select only one type to see properties here.';

  @override
  String get detailsTabMultipleActorsTitle => 'Multiple Actors';

  @override
  String get detailsTabShowOutlinerButtonLabel => 'Show Outliner';

  @override
  String get dropdownSelectorEnabledLabel => 'Enabled';

  @override
  String get dropdownSelectorDisabledLabel => 'Disabled';

  @override
  String get engineConnectionLostMessage => 'Lost connection to Unreal Engine.';

  @override
  String get eulaAcceptButtonLabel => 'Accept and Continue';

  @override
  String get eulaAppBarTitle => 'License';

  @override
  String get formErrorInvalidIPAddress => 'Invalid IP address';

  @override
  String get formErrorInvalidNetworkPort => 'Invalid port';

  @override
  String get hintIPAddress => 'IP Address';

  @override
  String get hintNetworkPort => 'Port';

  @override
  String get lockControls => 'Lock Controls';

  @override
  String get menuSettings => 'Settings';

  @override
  String get mismatchedValuesLabel => 'Multiple Values';

  @override
  String get modalDismissLabel => 'Dismiss';

  @override
  String get moreActions => 'More Actions';

  @override
  String get nDisplaySelectorModalConnectButtonLabel => 'Connect';

  @override
  String get newActorNameChromakeyCard => 'ChromakeyCard';

  @override
  String get newActorNameColorCorrectRegion => 'ColorCorrectionRegion';

  @override
  String get newActorNameColorCorrectWindow => 'ColorCorrectionWindow';

  @override
  String get newActorNameFlag => 'Flag';

  @override
  String get newActorNameLightCard => 'LightCard';

  @override
  String get outlinerAddButtonLabel => 'Add';

  @override
  String get outlinerDeleteSelected => 'Delete Selected';

  @override
  String get outlinerDuplicateSelected => 'Duplicate Selected';

  @override
  String get outlinerEmptyMessage => 'Add an object to the world.';

  @override
  String get outlinerFiltersButtonTooltip => 'Filters';

  @override
  String get outlinerFocusSelected => 'Focus Selected';

  @override
  String get outlinerRenameSelected => 'Rename Selected';

  @override
  String get outlinerTitle => 'Outliner';

  @override
  String get outlinerToggleVisibility => 'Toggle Visibility';

  @override
  String get placeActorMenuAllTemplates => 'All Templates';

  @override
  String get placeActorMenuRecentlyPlaced => 'Recently Placed';

  @override
  String get projectionModeDome => 'Dome';

  @override
  String get projectionModeOrthographic => 'Orthographic';

  @override
  String get projectionModePerspective => 'Perspective';

  @override
  String get projectionModeUV => 'UV';

  @override
  String get propertyAutomaticLabel => 'Auto';

  @override
  String get propertyCCRType => 'Type';

  @override
  String get propertyColorGradingHighlightsMax => 'Highlights Max';

  @override
  String get propertyColorGradingHighlightsMin => 'Highlights Min';

  @override
  String get propertyColorGradingShadowsMax => 'Shadows Max';

  @override
  String get propertyColorGradingTint => 'Tint';

  @override
  String get propertyLightCardMask => 'Mask';

  @override
  String get propertyLightCardBlendingMode => 'Blending Mode';

  @override
  String get propertyLightCardScaleX => 'Scale X';

  @override
  String get propertyLightCardScaleY => 'Scale Y';

  @override
  String get propertyLightCardSortPriority => 'Sort Priority';

  @override
  String get propertyLightCardUVX => 'UV X';

  @override
  String get propertyLightCardUVY => 'UV Y';

  @override
  String get propertyLocationX => 'Location X';

  @override
  String get propertyLocationY => 'Location Y';

  @override
  String get propertyLocationZ => 'Location Z';

  @override
  String get propertyResetButtonTooltip => 'Reset Value';

  @override
  String get propertyRotationPitch => 'Rotation Pitch';

  @override
  String get propertyRotationYaw => 'Rotation Yaw';

  @override
  String get propertyRotationRoll => 'Rotation Roll';

  @override
  String get propertyScaleX => 'Scale X';

  @override
  String get propertyScaleY => 'Scale Y';

  @override
  String get propertyScaleZ => 'Scale Z';

  @override
  String get propertyTransformMode => 'Transform Mode';

  @override
  String get reconnectSettingMessage =>
      'Note: Changes to settings will be applied after reconnecting.';

  @override
  String get renameActorModalTitle => 'Rename Actor';

  @override
  String get renameColorGradingTargetTitle => 'Rename Color Grading Target';

  @override
  String get resetModeColorGradingNotSupported =>
      'Reset mode is not supported for per-viewport/per-node color grading with this version of Unreal Editor.';

  @override
  String get resetModeDisabledMessage => 'Reset mode is temporarily disabled.';

  @override
  String get resetModeToggleButtonTooltip => 'Toggle Reset Mode';

  @override
  String get settingsDialogAdvancedLabel => 'Advanced Settings';

  @override
  String get settingsDialogApplicationAboutLabel => 'About';

  @override
  String get settingsDialogApplicationHelpLabel => 'Help';

  @override
  String get settingsDialogApplicationLogLabel => 'Application Log';

  @override
  String get settingsDialogCompressionLabel => 'Compression Mode';

  @override
  String get settingsDialogDisconnectButtonLabel => 'Disconnect';

  @override
  String get settingsDialogRootActorSettingLabel => 'nDisplay Root Actor';

  @override
  String get settingsDialogTitle => 'Settings';

  @override
  String get showPassphraseToggleLabel => 'Show Passphrase';

  @override
  String sliderKeyboardInputModalTitle(Object propertyLabel) {
    return '$propertyLabel Value';
  }

  @override
  String get sliderSpeed => 'Slider Speed';

  @override
  String get stageMapControlModeMap => 'Map Control Mode';

  @override
  String get stageMapControlModeObject => 'Object Control Mode';

  @override
  String get stageMapProjectionMode => 'Projection Mode';

  @override
  String get stageMapRealTimeWarning =>
      'WARNING: Real-time rendering is disabled in the editor.\nnDisplay previews and light card positions may not update correctly.';

  @override
  String get stageMapShowOnlySelectedPinsOn => 'Show Only Selected Pins';

  @override
  String get stageMapShowOnlySelectedPinsOff => 'Show All Pins';

  @override
  String get stageMapViewMenuLabel => 'View';

  @override
  String get stageMapViewMenuOrientationBack => 'Back';

  @override
  String get stageMapViewMenuOrientationBottom => 'Bottom';

  @override
  String get stageMapViewMenuOrientationFront => 'Front';

  @override
  String get stageMapViewMenuOrientationLeft => 'Left';

  @override
  String get stageMapViewMenuOrientationRight => 'Right';

  @override
  String get stageMapViewMenuOrientationTop => 'Top';

  @override
  String get stageMapViewMenuOptionsReset => 'Reset Camera';

  @override
  String get stageMapViewMenuSectionOptions => 'View Options';

  @override
  String get stageMapViewMenuSectionOrientation => 'View Orientation';

  @override
  String stepPropertyButtonTooltip(Object propertyLabel, Object stepSize) {
    return '$propertyLabel $stepSize';
  }

  @override
  String get tabTitleColorGrading => 'Color Grading';

  @override
  String get tabTitleCamera => 'Camera Settings';

  @override
  String get tabTitleDetails => 'Details';

  @override
  String get tabTitleStageMap => 'Stage Map';

  @override
  String get tabTitleWebBrowser => 'Web Browser';

  @override
  String get trackpadTitle => 'Trackpad';

  @override
  String get templateMenuEmptyMessage => 'No templates found.';

  @override
  String get toggleMultiselectTooltip => 'Toggle Multi-Select';

  @override
  String get transactionAddColorGradingTarget => 'Add Color Grading Setting';

  @override
  String get transactionChangeTransformModes => 'Change Transform Modes';

  @override
  String transactionEditProperty(Object propertyLabel) {
    return 'Edit $propertyLabel';
  }

  @override
  String get transactionRenameColorGradingTarget =>
      'Rename Color Grading Setting';

  @override
  String transactionResetProperty(Object propertyLabel) {
    return 'Reset $propertyLabel to Default';
  }

  @override
  String transactionStepProperty(Object propertyLabel, Object stepSize) {
    return 'Adjust $propertyLabel by $stepSize';
  }

  @override
  String get transactionSpawnActor => 'Spawn Actor from Stage App';

  @override
  String get transactionToggleColorGradingEnable =>
      'Toggle Color Grading Enable';

  @override
  String get transactionTransformStageActors => 'Transform Stage Actors';

  @override
  String get transformModeAbsolute => 'Absolute';

  @override
  String get transformModeRelative => 'Relative';

  @override
  String get unlockControls => 'Unlock Controls';

  @override
  String get warningNoRootActors =>
      'There are no active nDisplay root actors in the editor. Load a map with one to start using Unreal Stage.';

  @override
  String get webBrowserConnectionDataFailedMessage =>
      'Failed to retrieve connection data from engine. See app logs for more details.';

  @override
  String get webBrowserReconnectButtonLabel => 'Attempt to Reconnect';

  @override
  String get webBrowserRefreshButtonTooltip => 'Refresh Browser';

  @override
  String get webBrowserUnsupportedMessage =>
      'Web browser is unsupported on this platform.';
}
