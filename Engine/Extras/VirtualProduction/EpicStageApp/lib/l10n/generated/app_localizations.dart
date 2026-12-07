import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_localizations/flutter_localizations.dart';
import 'package:intl/intl.dart' as intl;

import 'app_localizations_en.dart';
import 'app_localizations_ja.dart';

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
  static const List<Locale> supportedLocales = <Locale>[
    Locale('en'),
    Locale('ja'),
  ];

  /// Display name for a base Actor
  ///
  /// In en, this message translates to:
  /// **'Actor'**
  String get actorNameActor;

  /// Display name for a DisplayClusterChromakeyCardActor
  ///
  /// In en, this message translates to:
  /// **'Chromakey Card'**
  String get actorNameChromakeyCard;

  /// Display name for a ColorCorrectRegion
  ///
  /// In en, this message translates to:
  /// **'Color Correct Region'**
  String get actorNameColorCorrectRegion;

  /// Display name for a ColorCorrectWindow
  ///
  /// In en, this message translates to:
  /// **'Color Correct Window'**
  String get actorNameColorCorrectWindow;

  /// Display name for a DisplayClusterRootActor
  ///
  /// In en, this message translates to:
  /// **'nDisplay Root Actor'**
  String get actorNameDisplayClusterRoot;

  /// Display name for a light card marked as a flag
  ///
  /// In en, this message translates to:
  /// **'Flag'**
  String get actorNameFlag;

  /// Display name for a DisplayClusterLightCardActor
  ///
  /// In en, this message translates to:
  /// **'Light Card'**
  String get actorNameLightCard;

  /// Display name for a PostProcessVolume
  ///
  /// In en, this message translates to:
  /// **'Post Process Volume'**
  String get actorNamePostProcessVolume;

  /// Text shown on the button that adds a new actor to the stage
  ///
  /// In en, this message translates to:
  /// **'Add'**
  String get addActorButton;

  /// Default name for a newly-added color grading target
  ///
  /// In en, this message translates to:
  /// **'New Color Grading Setting'**
  String get addColorGradingTargetDefaultName;

  /// Title for the modal shown when adding a color grading target
  ///
  /// In en, this message translates to:
  /// **'Add Color Grading Setting'**
  String get addColorGradingTargetTitle;

  /// The app's title
  ///
  /// In en, this message translates to:
  /// **'Unreal Stage'**
  String get appTitle;

  /// Label for the camera tab section containing general camera settings
  ///
  /// In en, this message translates to:
  /// **'Camera Settings'**
  String get cameraTabCameraPropertiesLabel;

  /// Label for the dropdown that enables/disables depth of field compensation
  ///
  /// In en, this message translates to:
  /// **'Depth of Field Compensation'**
  String get cameraTabDepthOfFieldCompensationLabel;

  /// Label for the setting controlling the camera's distance to the wall
  ///
  /// In en, this message translates to:
  /// **'Distance to Wall'**
  String get cameraTabDepthOfFieldDistanceToWallLabel;

  /// Label for the camera tab section containing depth of field properties
  ///
  /// In en, this message translates to:
  /// **'ICVFX Depth of Field'**
  String get cameraTabDepthOfFieldPropertiesLabel;

  /// Label for the camera tab section containing camera focus settings
  ///
  /// In en, this message translates to:
  /// **'Focus Settings'**
  String get cameraTabFocusPropertiesLabel;

  /// Label for the relative X offset of the camera's focus tracking
  ///
  /// In en, this message translates to:
  /// **'Relative Offset X'**
  String get cameraTabFocusRelativeOffsetXLabel;

  /// Label for the relative Y offset of the camera's focus tracking
  ///
  /// In en, this message translates to:
  /// **'Relative Offset Y'**
  String get cameraTabFocusRelativeOffsetYLabel;

  /// Label for the relative Z offset of the camera's focus tracking
  ///
  /// In en, this message translates to:
  /// **'Relative Offset Z'**
  String get cameraTabFocusRelativeOffsetZLabel;

  /// Warning text shown when the cine camera is invalid
  ///
  /// In en, this message translates to:
  /// **'Unloaded reference to Cine Camera Actor on {cameraName}.\n\nView Application Log for details.'**
  String cameraTabInvalidCineCameraWarning(Object cameraName);

  /// Label for button that opens the Application Log
  ///
  /// In en, this message translates to:
  /// **'View Application Log'**
  String get cameraTabOpenApplicationLogButtonLabel;

  /// Label for an actor reference that has no value
  ///
  /// In en, this message translates to:
  /// **'None'**
  String get actorReferenceNoneLabel;

  /// Label for an actor reference for which we couldn't retrieve a name
  ///
  /// In en, this message translates to:
  /// **'Invalid'**
  String get actorReferenceInvalidLabel;

  /// Label for the alpha component of a color
  ///
  /// In en, this message translates to:
  /// **'Alpha'**
  String get colorComponentAlpha;

  /// Label for the red component of a color
  ///
  /// In en, this message translates to:
  /// **'Blue'**
  String get colorComponentBlue;

  /// Label for the red component of a color
  ///
  /// In en, this message translates to:
  /// **'Green'**
  String get colorComponentGreen;

  /// Label for the hue component of a color
  ///
  /// In en, this message translates to:
  /// **'Hue'**
  String get colorComponentHue;

  /// Label for the luminance component of a color
  ///
  /// In en, this message translates to:
  /// **'Luminance'**
  String get colorComponentLuminance;

  /// Label for the red component of a color
  ///
  /// In en, this message translates to:
  /// **'Red'**
  String get colorComponentRed;

  /// Label for the saturation component of a color
  ///
  /// In en, this message translates to:
  /// **'Saturation'**
  String get colorComponentSaturation;

  /// Label for the value component of a color
  ///
  /// In en, this message translates to:
  /// **'Value'**
  String get colorComponentValue;

  /// Tooltip for the button that adds a new entry in the list for per-node/per-viewport color grading.
  ///
  /// In en, this message translates to:
  /// **'Add Entry'**
  String get colorGradingOutlinerAddTargetButtonTooltip;

  /// Tooltip for the button that adds a new entry in the list for per-node/per-viewport color grading.
  ///
  /// In en, this message translates to:
  /// **'Delete Entry'**
  String get colorGradingOutlinerDeleteTargetButtonTooltip;

  /// Tooltip for the button that renames an entry in the list for per-node/per-viewport color grading.
  ///
  /// In en, this message translates to:
  /// **'Rename Entry'**
  String get colorGradingOutlinerRenameTargetButtonTooltip;

  /// Label for the color grading target that applies to all nodes of an ICVFX camera.
  ///
  /// In en, this message translates to:
  /// **'All Nodes'**
  String get colorGradingOutlinerTargetAllNodes;

  /// Label for the color grading target that applies to an entire nDisplay cluster.
  ///
  /// In en, this message translates to:
  /// **'Entire Cluster'**
  String get colorGradingOutlinerTargetEntireCluster;

  /// Message shown in the target list in the color grading tab's outliner when there are no targets to display (e.g. when a PPV is selected).
  ///
  /// In en, this message translates to:
  /// **'No nDisplay component selected.'**
  String get colorGradingOutlinerTargetListEmptyMessage;

  /// Title used in the target list in the color grading tab's outliner when no more specific title applies (e.g. when a PPV is selected).
  ///
  /// In en, this message translates to:
  /// **'nDisplay Color Grading'**
  String get colorGradingOutlinerTargetListTitleGeneric;

  /// Title used in the target list in the color grading tab's outliner when an object with per-node settings is selected.
  ///
  /// In en, this message translates to:
  /// **'Per-Node Color Grading'**
  String get colorGradingOutlinerTargetListTitlePerNode;

  /// Title used in the target list in the color grading tab's outliner when an object with per-viewport settings is selected.
  ///
  /// In en, this message translates to:
  /// **'Per-Viewport Color Grading'**
  String get colorGradingOutlinerTargetListTitlePerViewport;

  /// Label for the global color grading range
  ///
  /// In en, this message translates to:
  /// **'Global'**
  String get colorGradingRangeGlobal;

  /// Label for the highlights color grading range
  ///
  /// In en, this message translates to:
  /// **'Highlights'**
  String get colorGradingRangeHighlights;

  /// Label for the midtones color grading range
  ///
  /// In en, this message translates to:
  /// **'Midtones'**
  String get colorGradingRangeMidtones;

  /// Label for the shadows color grading range
  ///
  /// In en, this message translates to:
  /// **'Shadows'**
  String get colorGradingRangeShadows;

  /// Label for the contrast subproperty of a color grading range
  ///
  /// In en, this message translates to:
  /// **'Contrast'**
  String get colorGradingSubpropertyContrast;

  /// Label for the gain subproperty of a color grading range
  ///
  /// In en, this message translates to:
  /// **'Gain'**
  String get colorGradingSubpropertyGain;

  /// Label for the gamma subproperty of a color grading range
  ///
  /// In en, this message translates to:
  /// **'Gamma'**
  String get colorGradingSubpropertyGamma;

  /// Label for the offset subproperty of a color grading range
  ///
  /// In en, this message translates to:
  /// **'Offset'**
  String get colorGradingSubpropertyOffset;

  /// Label for the saturation subproperty of a color grading range
  ///
  /// In en, this message translates to:
  /// **'Saturation'**
  String get colorGradingSubpropertySaturation;

  /// Label for the section containing appearance properties in tabs that control actor colors
  ///
  /// In en, this message translates to:
  /// **'Appearance'**
  String get colorTabAppearancePropertiesLabel;

  /// Label for the section containing orientation properties in tabs that control actor colors
  ///
  /// In en, this message translates to:
  /// **'Orientation'**
  String get colorTabOrientationPropertiesLabel;

  /// Label for the section containing transform properties in tabs that control actor colors
  ///
  /// In en, this message translates to:
  /// **'Transform'**
  String get colorTabTransformPropertiesLabel;

  /// Label for the HSV color mode used in the color wheel
  ///
  /// In en, this message translates to:
  /// **'HSV'**
  String get colorWheelColorModeHSV;

  /// Label for the RGB color mode used in the color wheel
  ///
  /// In en, this message translates to:
  /// **'RGB'**
  String get colorWheelColorModeRGB;

  /// Tooltip for the button that shows the color wheel's sliders display mode
  ///
  /// In en, this message translates to:
  /// **'Show Sliders'**
  String get colorWheelShowSliders;

  /// Tooltip for the button that shows the color wheel's wheel display mode
  ///
  /// In en, this message translates to:
  /// **'Show Color Wheel'**
  String get colorWheelShowWheel;

  /// Label used to indicate no compression mode.
  ///
  /// In en, this message translates to:
  /// **'None'**
  String get compressionModeNone;

  /// Label used to indicate the zlib compression mode.
  ///
  /// In en, this message translates to:
  /// **'zlib'**
  String get compressionModeZlib;

  /// Label of the button shown when the connect screen has no connections to display
  ///
  /// In en, this message translates to:
  /// **'New Connection'**
  String get connectScreenAllConnectionsPanelEmptyButtonLabel;

  /// Message shown when no engine instances are detected
  ///
  /// In en, this message translates to:
  /// **'No Unreal Engine connections detected.'**
  String get connectScreenAllConnectionsPanelEmptyMessage;

  /// Title for the panel showing all detected engine instances in the connection screen
  ///
  /// In en, this message translates to:
  /// **'All Unreal Engine Connections'**
  String get connectScreenAllConnectionsPanelTitle;

  /// Message shown when the connect screen beacon fails to search the network for Unreal Engine instances
  ///
  /// In en, this message translates to:
  /// **'Unreal Stage is having trouble searching the network for Unreal Engine.\n\nTry using the \"Connect manually\" option.'**
  String get connectScreenBeaconFailedMessage;

  /// Message in the spinner dialog shown while waiting for the engine to connect at the given address
  ///
  /// In en, this message translates to:
  /// **'Connecting to {address}...'**
  String connectScreenConnectDialogMessage(Object address);

  /// Title of the spinner dialog shown while waiting for the engine to connect
  ///
  /// In en, this message translates to:
  /// **'Connect to Unreal Engine'**
  String get connectScreenConnectDialogTitle;

  /// Title of the form shown when connecting to a new engine by manually entering its information
  ///
  /// In en, this message translates to:
  /// **'New Connection'**
  String get connectScreenConnectionFormTitle;

  /// Message body of the dialog shown when the connection to the given address fails to complete
  ///
  /// In en, this message translates to:
  /// **'Unable to connect to <b>{address}</b>, please check the IP address and network status of the Unreal Engine instance and try again.'**
  String connectScreenFailedDialogMessage(Object address);

  /// Title of the dialog shown when the connection fails to complete
  ///
  /// In en, this message translates to:
  /// **'Failed to Connect'**
  String get connectScreenFailedDialogTitle;

  /// Label for a connection entry for which the user manually entered an IP
  ///
  /// In en, this message translates to:
  /// **'Manual Connection'**
  String get connectScreenManualConnectionLabel;

  /// Label for the button to connect to the most recent engine connection
  ///
  /// In en, this message translates to:
  /// **'Most Recent'**
  String get connectScreenMostRecentButtonLabel;

  /// Label for the button to connect to a new engine instance
  ///
  /// In en, this message translates to:
  /// **'Enter IP Address'**
  String get connectScreenNewConnectionButtonLabel;

  /// Title for the button to connect to a new engine instance
  ///
  /// In en, this message translates to:
  /// **'New Unreal Engine Connection'**
  String get connectScreenNewConnectionButtonTitle;

  /// Title for the modal shown when the user needs to enter a passphrase to finish connecting.
  ///
  /// In en, this message translates to:
  /// **'Remote Control Passphrase'**
  String get connectScreenPasshphraseModalTitle;

  /// Message shown when the user is disconnected because their passphrase is no longer valid.
  ///
  /// In en, this message translates to:
  /// **'Disconnected due to invalid passphrase. Please enter the new passphrase.'**
  String get connectScreenPassphraseDisconnectErrorMessage;

  /// Message shown when the user enters an incorrect password.
  ///
  /// In en, this message translates to:
  /// **'Invalid passphrase. Please try again.'**
  String get connectScreenPassphraseIncorrectErrorMessage;

  /// Title for the quick connect panel in the connection screen
  ///
  /// In en, this message translates to:
  /// **'Quick Connect'**
  String get connectScreenQuickConnectPanelTitle;

  /// Message of the dialog shown when the user needs to select a root nDisplay actor before completing the connection
  ///
  /// In en, this message translates to:
  /// **'The current scene contains multiple nDisplay Root Actors. Please select one to control.'**
  String get connectScreenRootActorDialogMessage;

  /// Title of the dialog shown when the user needs to select a root nDisplay actor before completing the connection
  ///
  /// In en, this message translates to:
  /// **'Select nDisplay Root Actor'**
  String get connectScreenRootActorDialogTitle;

  /// Message shown when no actors are selected in the details tab
  ///
  /// In en, this message translates to:
  /// **'Select an object to view details.'**
  String get detailsTabEmptyMessage;

  /// Message shown when multiple actors of incompatible types are selected in the details tab
  ///
  /// In en, this message translates to:
  /// **'A mix of actor types are selected. Select only one type to see properties here.'**
  String get detailsTabMixedActorsMessage;

  /// Label shown in the details tab title bar when multiple actors are selected
  ///
  /// In en, this message translates to:
  /// **'Multiple Actors'**
  String get detailsTabMultipleActorsTitle;

  /// Label for the button in the details tab that shows the outliner panel
  ///
  /// In en, this message translates to:
  /// **'Show Outliner'**
  String get detailsTabShowOutlinerButtonLabel;

  /// Label for a dropdown selector for a Boolean value which is true
  ///
  /// In en, this message translates to:
  /// **'Enabled'**
  String get dropdownSelectorEnabledLabel;

  /// Label for a dropdown selector for a Boolean value which is false
  ///
  /// In en, this message translates to:
  /// **'Disabled'**
  String get dropdownSelectorDisabledLabel;

  /// Message shown when the engine connection is lost
  ///
  /// In en, this message translates to:
  /// **'Lost connection to Unreal Engine.'**
  String get engineConnectionLostMessage;

  /// Label for button when accepting EULA aggrement/terms
  ///
  /// In en, this message translates to:
  /// **'Accept and Continue'**
  String get eulaAcceptButtonLabel;

  /// Title for the EULA screen
  ///
  /// In en, this message translates to:
  /// **'License'**
  String get eulaAppBarTitle;

  /// Message shown when the user enters an invalid IP address
  ///
  /// In en, this message translates to:
  /// **'Invalid IP address'**
  String get formErrorInvalidIPAddress;

  /// Message shown when the user enters an invalid network port number
  ///
  /// In en, this message translates to:
  /// **'Invalid port'**
  String get formErrorInvalidNetworkPort;

  /// Hint text shown in an input form for an IP address
  ///
  /// In en, this message translates to:
  /// **'IP Address'**
  String get hintIPAddress;

  /// Hint text shown in an input form for a network port number
  ///
  /// In en, this message translates to:
  /// **'Port'**
  String get hintNetworkPort;

  /// Label for the button that locks all controls
  ///
  /// In en, this message translates to:
  /// **'Lock Controls'**
  String get lockControls;

  /// Label for the settings menu
  ///
  /// In en, this message translates to:
  /// **'Settings'**
  String get menuSettings;

  /// Label for a single-value display when multiple objects are selected, but their values differ
  ///
  /// In en, this message translates to:
  /// **'Multiple Values'**
  String get mismatchedValuesLabel;

  /// Semantic label for the barrier area around a modal that dismisses the modal when tapped
  ///
  /// In en, this message translates to:
  /// **'Dismiss'**
  String get modalDismissLabel;

  /// Label for a button that shows an overflow list of more actions
  ///
  /// In en, this message translates to:
  /// **'More Actions'**
  String get moreActions;

  /// Label for connection button when selecting nDisplay RootActor during initial connection to Unreal Engine
  ///
  /// In en, this message translates to:
  /// **'Connect'**
  String get nDisplaySelectorModalConnectButtonLabel;

  /// Base name to assign to a newly-created chromakey card
  ///
  /// In en, this message translates to:
  /// **'ChromakeyCard'**
  String get newActorNameChromakeyCard;

  /// Base name to assign to a newly-created color correct region
  ///
  /// In en, this message translates to:
  /// **'ColorCorrectionRegion'**
  String get newActorNameColorCorrectRegion;

  /// Base name to assign to a newly-created color correct window
  ///
  /// In en, this message translates to:
  /// **'ColorCorrectionWindow'**
  String get newActorNameColorCorrectWindow;

  /// Base name to assign to a newly-created flag
  ///
  /// In en, this message translates to:
  /// **'Flag'**
  String get newActorNameFlag;

  /// Base name to assign to a newly-created light card
  ///
  /// In en, this message translates to:
  /// **'LightCard'**
  String get newActorNameLightCard;

  /// Label shown on the add button when the outliner is empty
  ///
  /// In en, this message translates to:
  /// **'Add'**
  String get outlinerAddButtonLabel;

  /// Label for an option that deletes all selected actors from the outliner
  ///
  /// In en, this message translates to:
  /// **'Delete Selected'**
  String get outlinerDeleteSelected;

  /// Label for an option that duplicates all selected actors from the outliner
  ///
  /// In en, this message translates to:
  /// **'Duplicate Selected'**
  String get outlinerDuplicateSelected;

  /// Message shown when the outliner is empty
  ///
  /// In en, this message translates to:
  /// **'Add an object to the world.'**
  String get outlinerEmptyMessage;

  /// Tooltip for a button that shows a list of filters in the outliner
  ///
  /// In en, this message translates to:
  /// **'Filters'**
  String get outlinerFiltersButtonTooltip;

  /// Label for an option that focuses the selected actor from the outliner
  ///
  /// In en, this message translates to:
  /// **'Focus Selected'**
  String get outlinerFocusSelected;

  /// Label for an option that renames the selected actor from the outliner
  ///
  /// In en, this message translates to:
  /// **'Rename Selected'**
  String get outlinerRenameSelected;

  /// Title for the outliner panel
  ///
  /// In en, this message translates to:
  /// **'Outliner'**
  String get outlinerTitle;

  /// Tooltip for a button that toggles visibility for the selected actors in the outliner
  ///
  /// In en, this message translates to:
  /// **'Toggle Visibility'**
  String get outlinerToggleVisibility;

  /// Label for the item in the Place Actors menu that shows all templates available
  ///
  /// In en, this message translates to:
  /// **'All Templates'**
  String get placeActorMenuAllTemplates;

  /// Label for the section of the Place Actors menu containing actors that have recently been placed
  ///
  /// In en, this message translates to:
  /// **'Recently Placed'**
  String get placeActorMenuRecentlyPlaced;

  /// Label for the dome/azimuthal projection mode
  ///
  /// In en, this message translates to:
  /// **'Dome'**
  String get projectionModeDome;

  /// Label for the orthographic projection mode
  ///
  /// In en, this message translates to:
  /// **'Orthographic'**
  String get projectionModeOrthographic;

  /// Label for the perspective projection mode
  ///
  /// In en, this message translates to:
  /// **'Perspective'**
  String get projectionModePerspective;

  /// Label for the UV projection mode
  ///
  /// In en, this message translates to:
  /// **'UV'**
  String get projectionModeUV;

  /// Short label indicating that a setting is automatically controlled
  ///
  /// In en, this message translates to:
  /// **'Auto'**
  String get propertyAutomaticLabel;

  /// Override label for a CCR's Type/shape property
  ///
  /// In en, this message translates to:
  /// **'Type'**
  String get propertyCCRType;

  /// Override for a color grading value's HighlightsMax value
  ///
  /// In en, this message translates to:
  /// **'Highlights Max'**
  String get propertyColorGradingHighlightsMax;

  /// Override for a color grading value's HighlightsMin value
  ///
  /// In en, this message translates to:
  /// **'Highlights Min'**
  String get propertyColorGradingHighlightsMin;

  /// Override for a color grading value's ShadowsMax value
  ///
  /// In en, this message translates to:
  /// **'Shadows Max'**
  String get propertyColorGradingShadowsMax;

  /// Override label for a color grading target's "WhiteTint" property
  ///
  /// In en, this message translates to:
  /// **'Tint'**
  String get propertyColorGradingTint;

  /// Override label for a lightcard's "Mask" property
  ///
  /// In en, this message translates to:
  /// **'Mask'**
  String get propertyLightCardMask;

  /// Override label for a lightcard's "Blending Mode" property
  ///
  /// In en, this message translates to:
  /// **'Blending Mode'**
  String get propertyLightCardBlendingMode;

  /// Override label for a lightcard's X scale property
  ///
  /// In en, this message translates to:
  /// **'Scale X'**
  String get propertyLightCardScaleX;

  /// Override label for a lightcard's Y scale property
  ///
  /// In en, this message translates to:
  /// **'Scale Y'**
  String get propertyLightCardScaleY;

  /// Override label for a lightcard's "Sort Priority" property
  ///
  /// In en, this message translates to:
  /// **'Sort Priority'**
  String get propertyLightCardSortPriority;

  /// Override label for a UV lightcard's X position property
  ///
  /// In en, this message translates to:
  /// **'UV X'**
  String get propertyLightCardUVX;

  /// Override label for a UV lightcard's Y position property
  ///
  /// In en, this message translates to:
  /// **'UV Y'**
  String get propertyLightCardUVY;

  /// Override label for an actor's X location property
  ///
  /// In en, this message translates to:
  /// **'Location X'**
  String get propertyLocationX;

  /// Override label for an actor's Y location property
  ///
  /// In en, this message translates to:
  /// **'Location Y'**
  String get propertyLocationY;

  /// Override label for an actor's Z location property
  ///
  /// In en, this message translates to:
  /// **'Location Z'**
  String get propertyLocationZ;

  /// Tooltip shown on the reset button for properties
  ///
  /// In en, this message translates to:
  /// **'Reset Value'**
  String get propertyResetButtonTooltip;

  /// Override label for an actor's Pitch rotation property
  ///
  /// In en, this message translates to:
  /// **'Rotation Pitch'**
  String get propertyRotationPitch;

  /// Override label for an actor's Yaw rotation property
  ///
  /// In en, this message translates to:
  /// **'Rotation Yaw'**
  String get propertyRotationYaw;

  /// Override label for an actor's Roll rotation property
  ///
  /// In en, this message translates to:
  /// **'Rotation Roll'**
  String get propertyRotationRoll;

  /// Override label for an actor's X scale property
  ///
  /// In en, this message translates to:
  /// **'Scale X'**
  String get propertyScaleX;

  /// Override label for an actor's Y scale property
  ///
  /// In en, this message translates to:
  /// **'Scale Y'**
  String get propertyScaleY;

  /// Override label for an actor's Z scale property
  ///
  /// In en, this message translates to:
  /// **'Scale Z'**
  String get propertyScaleZ;

  /// Label for the mode used to control an actor's transform
  ///
  /// In en, this message translates to:
  /// **'Transform Mode'**
  String get propertyTransformMode;

  /// Message shown on screens for settings that will only be applied after the user reconnects to the engine.
  ///
  /// In en, this message translates to:
  /// **'Note: Changes to settings will be applied after reconnecting.'**
  String get reconnectSettingMessage;

  /// Title for the modal shown when renaming an actor
  ///
  /// In en, this message translates to:
  /// **'Rename Actor'**
  String get renameActorModalTitle;

  /// Title for the modal shown when renaming a color grading target
  ///
  /// In en, this message translates to:
  /// **'Rename Color Grading Target'**
  String get renameColorGradingTargetTitle;

  /// Message shown when reset mode is not supported for color grading by the engine version
  ///
  /// In en, this message translates to:
  /// **'Reset mode is not supported for per-viewport/per-node color grading with this version of Unreal Editor.'**
  String get resetModeColorGradingNotSupported;

  /// Message shown when reset mode is temporarily disabled
  ///
  /// In en, this message translates to:
  /// **'Reset mode is temporarily disabled.'**
  String get resetModeDisabledMessage;

  /// Tooltip for the button that toggles reset mode on/off
  ///
  /// In en, this message translates to:
  /// **'Toggle Reset Mode'**
  String get resetModeToggleButtonTooltip;

  /// Label for the advanced settings item in the settings menu
  ///
  /// In en, this message translates to:
  /// **'Advanced Settings'**
  String get settingsDialogAdvancedLabel;

  /// Label for the about item in the settings menu
  ///
  /// In en, this message translates to:
  /// **'About'**
  String get settingsDialogApplicationAboutLabel;

  /// Label for the help item in the settings menu
  ///
  /// In en, this message translates to:
  /// **'Help'**
  String get settingsDialogApplicationHelpLabel;

  /// Label for the application log item in the settings menu
  ///
  /// In en, this message translates to:
  /// **'Application Log'**
  String get settingsDialogApplicationLogLabel;

  /// Label for the compression mode item in the settings menu
  ///
  /// In en, this message translates to:
  /// **'Compression Mode'**
  String get settingsDialogCompressionLabel;

  /// Label for the disconnect button in the settings menu
  ///
  /// In en, this message translates to:
  /// **'Disconnect'**
  String get settingsDialogDisconnectButtonLabel;

  /// Label for the setting for the selected the root actor
  ///
  /// In en, this message translates to:
  /// **'nDisplay Root Actor'**
  String get settingsDialogRootActorSettingLabel;

  /// Title for the settings dialog
  ///
  /// In en, this message translates to:
  /// **'Settings'**
  String get settingsDialogTitle;

  /// Label for a button that toggles whether a passphrase's characters are shown.
  ///
  /// In en, this message translates to:
  /// **'Show Passphrase'**
  String get showPassphraseToggleLabel;

  /// Title shown in the modal dialog for using the keyboard to directly enter a property's value. propertyLabel is the display name of the property
  ///
  /// In en, this message translates to:
  /// **'{propertyLabel} Value'**
  String sliderKeyboardInputModalTitle(Object propertyLabel);

  /// Label for the app-wide slider speed setting
  ///
  /// In en, this message translates to:
  /// **'Slider Speed'**
  String get sliderSpeed;

  /// Label for the map control mode button in the stage map
  ///
  /// In en, this message translates to:
  /// **'Map Control Mode'**
  String get stageMapControlModeMap;

  /// Label for the object control mode button in the stage map
  ///
  /// In en, this message translates to:
  /// **'Object Control Mode'**
  String get stageMapControlModeObject;

  /// Label for the projection mode selector in the stage map
  ///
  /// In en, this message translates to:
  /// **'Projection Mode'**
  String get stageMapProjectionMode;

  /// Warning shown on the stage map when real-time mode is disabled in the editor
  ///
  /// In en, this message translates to:
  /// **'WARNING: Real-time rendering is disabled in the editor.\nnDisplay previews and light card positions may not update correctly.'**
  String get stageMapRealTimeWarning;

  /// Label for the toggle button that will hide all but the selected pins
  ///
  /// In en, this message translates to:
  /// **'Show Only Selected Pins'**
  String get stageMapShowOnlySelectedPinsOn;

  /// Label for the toggle button that will show all pins
  ///
  /// In en, this message translates to:
  /// **'Show All Pins'**
  String get stageMapShowOnlySelectedPinsOff;

  /// Label for the drop-down menu that controls the view angle on the stage map
  ///
  /// In en, this message translates to:
  /// **'View'**
  String get stageMapViewMenuLabel;

  /// Label for a camera orientation that sees the stage from the back
  ///
  /// In en, this message translates to:
  /// **'Back'**
  String get stageMapViewMenuOrientationBack;

  /// Label for a camera orientation that sees the stage from the bottom
  ///
  /// In en, this message translates to:
  /// **'Bottom'**
  String get stageMapViewMenuOrientationBottom;

  /// Label for a camera orientation that sees the stage from the front
  ///
  /// In en, this message translates to:
  /// **'Front'**
  String get stageMapViewMenuOrientationFront;

  /// Label for a camera orientation that sees the stage from the left
  ///
  /// In en, this message translates to:
  /// **'Left'**
  String get stageMapViewMenuOrientationLeft;

  /// Label for a camera orientation that sees the stage from the right
  ///
  /// In en, this message translates to:
  /// **'Right'**
  String get stageMapViewMenuOrientationRight;

  /// Label for a camera orientation that sees the stage from the top
  ///
  /// In en, this message translates to:
  /// **'Top'**
  String get stageMapViewMenuOrientationTop;

  /// Label for a menu item that resets the camera's orientation to the default
  ///
  /// In en, this message translates to:
  /// **'Reset Camera'**
  String get stageMapViewMenuOptionsReset;

  /// Label for the section of the stage map's view menu that lists related options
  ///
  /// In en, this message translates to:
  /// **'View Options'**
  String get stageMapViewMenuSectionOptions;

  /// Label for the section of the stage map's view menu that sets the camera orientation
  ///
  /// In en, this message translates to:
  /// **'View Orientation'**
  String get stageMapViewMenuSectionOrientation;

  /// Tooltip for a button that changes a property named propertyLabel by the amount given by stepSize
  ///
  /// In en, this message translates to:
  /// **'{propertyLabel} {stepSize}'**
  String stepPropertyButtonTooltip(Object propertyLabel, Object stepSize);

  /// Title for the color grading tab
  ///
  /// In en, this message translates to:
  /// **'Color Grading'**
  String get tabTitleColorGrading;

  /// Title for the camera tab
  ///
  /// In en, this message translates to:
  /// **'Camera Settings'**
  String get tabTitleCamera;

  /// Title for the details tab
  ///
  /// In en, this message translates to:
  /// **'Details'**
  String get tabTitleDetails;

  /// Title for the stage map tab
  ///
  /// In en, this message translates to:
  /// **'Stage Map'**
  String get tabTitleStageMap;

  /// Title for the web browser tab
  ///
  /// In en, this message translates to:
  /// **'Web Browser'**
  String get tabTitleWebBrowser;

  /// Title for the floating trackpad window
  ///
  /// In en, this message translates to:
  /// **'Trackpad'**
  String get trackpadTitle;

  /// Message shown when the search results in the templates menu returns no results
  ///
  /// In en, this message translates to:
  /// **'No templates found.'**
  String get templateMenuEmptyMessage;

  /// Tooltip for the button that toggles multi-select
  ///
  /// In en, this message translates to:
  /// **'Toggle Multi-Select'**
  String get toggleMultiselectTooltip;

  /// Label for a transaction when the user adds a new color grading target
  ///
  /// In en, this message translates to:
  /// **'Add Color Grading Setting'**
  String get transactionAddColorGradingTarget;

  /// Label for a transaction that modifies the transform modes of one or more SceneComponents
  ///
  /// In en, this message translates to:
  /// **'Change Transform Modes'**
  String get transactionChangeTransformModes;

  /// Label for a transaction when the user edits a property named propertyLabel
  ///
  /// In en, this message translates to:
  /// **'Edit {propertyLabel}'**
  String transactionEditProperty(Object propertyLabel);

  /// Label for a transaction when the user edits the name of a color grading target
  ///
  /// In en, this message translates to:
  /// **'Rename Color Grading Setting'**
  String get transactionRenameColorGradingTarget;

  /// Label for a transaction when the user resets a property named propertyLabel to its default value
  ///
  /// In en, this message translates to:
  /// **'Reset {propertyLabel} to Default'**
  String transactionResetProperty(Object propertyLabel);

  /// Label for a transaction that changes a property named propertyLabel by the amount given by stepSize
  ///
  /// In en, this message translates to:
  /// **'Adjust {propertyLabel} by {stepSize}'**
  String transactionStepProperty(Object propertyLabel, Object stepSize);

  /// Label for a transaction when the user spawns an actor
  ///
  /// In en, this message translates to:
  /// **'Spawn Actor from Stage App'**
  String get transactionSpawnActor;

  /// Label for a transaction that toggles whether a color grading target is enabled
  ///
  /// In en, this message translates to:
  /// **'Toggle Color Grading Enable'**
  String get transactionToggleColorGradingEnable;

  /// Label for a transaction that transforms the placement of stage actors
  ///
  /// In en, this message translates to:
  /// **'Transform Stage Actors'**
  String get transactionTransformStageActors;

  /// Label for the Absolute transform mode
  ///
  /// In en, this message translates to:
  /// **'Absolute'**
  String get transformModeAbsolute;

  /// Label for the Relative transform mode
  ///
  /// In en, this message translates to:
  /// **'Relative'**
  String get transformModeRelative;

  /// Label for the button that unlocks all controls
  ///
  /// In en, this message translates to:
  /// **'Unlock Controls'**
  String get unlockControls;

  /// Warning pop-up shown when there are no nDisplay root actors available
  ///
  /// In en, this message translates to:
  /// **'There are no active nDisplay root actors in the editor. Load a map with one to start using Unreal Stage.'**
  String get warningNoRootActors;

  /// Message shown when the web browser fails to retrieve connection data from the engine
  ///
  /// In en, this message translates to:
  /// **'Failed to retrieve connection data from engine. See app logs for more details.'**
  String get webBrowserConnectionDataFailedMessage;

  /// Label for the button in the web browser tab that attempts to reconnect to the web remote control interface
  ///
  /// In en, this message translates to:
  /// **'Attempt to Reconnect'**
  String get webBrowserReconnectButtonLabel;

  /// Tooltip shown for the refresh button
  ///
  /// In en, this message translates to:
  /// **'Refresh Browser'**
  String get webBrowserRefreshButtonTooltip;

  /// Message shown when the web browser is unsupported on the current platform
  ///
  /// In en, this message translates to:
  /// **'Web browser is unsupported on this platform.'**
  String get webBrowserUnsupportedMessage;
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
      <String>['en', 'ja'].contains(locale.languageCode);

  @override
  bool shouldReload(_AppLocalizationsDelegate old) => false;
}

AppLocalizations lookupAppLocalizations(Locale locale) {
  // Lookup logic when only language code is specified.
  switch (locale.languageCode) {
    case 'en':
      return AppLocalizationsEn();
    case 'ja':
      return AppLocalizationsJa();
  }

  throw FlutterError(
    'AppLocalizations.delegate failed to load unsupported locale "$locale". This is likely '
    'an issue with the localizations generation tool. Please file an issue '
    'on GitHub with a reproducible sample app and the gen-l10n configuration '
    'that was used.',
  );
}
