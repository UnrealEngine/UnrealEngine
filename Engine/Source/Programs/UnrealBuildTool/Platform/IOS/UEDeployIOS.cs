// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class UEDeployIOS : UEBuildDeploy
	{
		public UEDeployIOS(ILogger inLogger)
			: base(inLogger)
		{
		}

		protected UnrealPluginLanguage? UPL = null;
		public delegate bool FilenameFilter(string inFilename);

		public bool ForDistribution
		{
			get => _forDistribution;
			set => _forDistribution = value;
		}
		bool _forDistribution = false;

		public class VersionUtilities
		{
			public static string? BuildDirectory
			{
				get;
				set;
			}
			public static string? GameName
			{
				get;
				set;
			}

			public static bool CustomLaunchscreenStoryboard = false;

			static string RunningVersionFilename => Path.Combine(BuildDirectory!, GameName + ".PackageVersionCounter");

			/// <summary>
			/// Reads the GameName.PackageVersionCounter from disk and bumps the minor version number in it
			/// </summary>
			/// <returns></returns>
			public static string ReadRunningVersion()
			{
				string currentVersion = "0.0";
				if (File.Exists(RunningVersionFilename))
				{
					currentVersion = File.ReadAllText(RunningVersionFilename);
				}

				return currentVersion;
			}

			/// <summary>
			/// Pulls apart a version string of one of the two following formats:
			///	  "7301.15 11-01 10:28"   (Major.Minor Date Time)
			///	  "7486.0"  (Major.Minor)
			/// </summary>
			/// <param name="cfBundleVersion"></param>
			/// <param name="versionMajor"></param>
			/// <param name="versionMinor"></param>
			/// <param name="timeStamp"></param>
			public static void PullApartVersion(string cfBundleVersion, out int versionMajor, out int versionMinor, out string timeStamp)
			{
				// Expecting source to be like "7301.15 11-01 10:28" or "7486.0"
				string[] parts = cfBundleVersion.Split([' ']);

				// Parse the version string
				string[] versionParts = parts[0].Split(['.']);

				if (!Int32.TryParse(versionParts[0], out versionMajor))
				{
					versionMajor = 0;
				}

				if ((versionParts.Length < 2) || (!Int32.TryParse(versionParts[1], out versionMinor)))
				{
					versionMinor = 0;
				}

				timeStamp = "";
				if (parts.Length > 1)
				{
					timeStamp = String.Join(" ", parts, 1, parts.Length - 1);
				}
			}

			public static string ConstructVersion(int majorVersion, int minorVersion)
			{
				return String.Format("{0}.{1}", majorVersion, minorVersion);
			}

			/// <summary>
			/// Parses the version string (expected to be of the form major.minor or major)
			/// Also parses the major.minor from the running version file and increments it's minor by 1.
			///
			/// If the running version major matches and the running version minor is newer, then the bundle version is updated.
			///
			/// In either case, the running version is set to the current bundle version number and written back out.
			/// </summary>
			/// <returns>The (possibly updated) bundle version</returns>
			public static string CalculateUpdatedMinorVersionString(string cfBundleVersion)
			{
				// Read the running version and bump it
				int runningMajorVersion;
				int runningMinorVersion;

				string runningVersion = ReadRunningVersion();
				PullApartVersion(runningVersion, out runningMajorVersion, out runningMinorVersion, out _);
				runningMinorVersion++;

				// Read the passed in version and bump it
				int majorVersion;
				int minorVersion;
				PullApartVersion(cfBundleVersion, out majorVersion, out minorVersion, out _);
				minorVersion++;

				// Combine them if the stub time is older
				if ((runningMajorVersion == majorVersion) && (runningMinorVersion > minorVersion))
				{
					// A subsequent cook on the same sync, the only time that we stomp on the stub version
					minorVersion = runningMinorVersion;
				}

				// Combine them together
				string resultVersionString = ConstructVersion(majorVersion, minorVersion);

				// Update the running version file
				Directory.CreateDirectory(Path.GetDirectoryName(RunningVersionFilename)!);
				File.WriteAllText(RunningVersionFilename, resultVersionString);

				return resultVersionString;
			}

			/// <summary>
			/// Updates the minor version in the CFBundleVersion key of the specified PList if this is a new package.
			/// Also updates the key EpicAppVersion with the bundle version and the current date/time (no year)
			/// </summary>
			public static string UpdateBundleVersion(string oldPList)
			{
				string cfBundleVersion;
				if (!Unreal.IsBuildMachine())
				{
					int index = oldPList.IndexOf("CFBundleVersion", StringComparison.Ordinal);
					if (index != -1)
					{
						int start = oldPList.IndexOf("<string>", index, StringComparison.Ordinal) + ("<string>").Length;
						cfBundleVersion = oldPList.Substring(start, oldPList.IndexOf("</string>", index, StringComparison.Ordinal) - start);
						cfBundleVersion = CalculateUpdatedMinorVersionString(cfBundleVersion);
					}
					else
					{
						cfBundleVersion = "0.0";
					}
				}
				else
				{
					// get the changelist
					cfBundleVersion = ReadOnlyBuildVersion.Current.Changelist.ToString();

				}

				return cfBundleVersion;
			}
		}

		protected virtual string GetTargetPlatformName()
		{
			return "IOS";
		}

		public static string EncodeBundleName(string plistValue, string projectName)
		{
			string result = plistValue.Replace("[PROJECT_NAME]", projectName, StringComparison.Ordinal).Replace("_", "", StringComparison.Ordinal);
			result = result.Replace("&", "&amp;", StringComparison.Ordinal);
			result = result.Replace("\"", "&quot;", StringComparison.Ordinal);
			result = result.Replace("\'", "&apos;", StringComparison.Ordinal);
			result = result.Replace("<", "&lt;", StringComparison.Ordinal);
			result = result.Replace(">", "&gt;", StringComparison.Ordinal);

			return result;
		}

		public static string GetMinimumOSVersion(string minVersion, ILogger logger)
		{
			string minVersionToReturn;
			switch (minVersion)
			{
				case "":
				case "IOS_15":
				case "IOS_Minimum":
					minVersionToReturn = "15.0";
					break;
				case "IOS_16":
					minVersionToReturn = "16.0";
					break;
				case "IOS_17":
					minVersionToReturn = "17.0";
					break;
				case "IOS_18":
					minVersionToReturn = "18.0";
					break;
				case "IOS_26":
					minVersionToReturn = "26.0";
					break;
				default:
					minVersionToReturn = "15.0";
					logger.LogInformation("MinimumiOSVersion {MinVersion} specified in ini file is no longer supported, defaulting to {MinVersionToReturn}", minVersion, minVersionToReturn);
					break;
			}
			return minVersionToReturn;
		}

		public static void WritePlistFile(FileReference plistFile, DirectoryReference? projectLocation, UnrealPluginLanguage? upl, UnrealTargetConfiguration config, string gameName, bool isUnrealGame, string projectName, ILogger logger)
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectLocation, UnrealTargetPlatform.IOS);
			// required capabilities
			List<string> requiredCaps = ["arm64", "metal"];

			// orientations
			string interfaceOrientation = "";
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "PreferredLandscapeOrientation", out string preferredLandscapeOrientation);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsLandscapeLeftOrientation", out bool supportsLandscapeLeft);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsLandscapeRightOrientation", out bool supportsLandscapeRight);

			if (supportsLandscapeLeft && supportsLandscapeRight)
			{
				// if both landscape orientations are present, set the UIInterfaceOrientation key
				// in the orientation list, the preferred orientation should be first
				if (preferredLandscapeOrientation == "LandscapeLeft")
				{
					interfaceOrientation = "\t<key>UIInterfaceOrientation</key>\n\t<string>UIInterfaceOrientationLandscapeLeft</string>\n";
				}
				else
				{
					// by default, landscape right is the preferred orientation - Apple's UI guidlines
					interfaceOrientation = "\t<key>UIInterfaceOrientation</key>\n\t<string>UIInterfaceOrientationLandscapeRight</string>\n";
				}
			}

			// ITunes file sharing
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsITunesFileSharing", out bool supportsITunesFileSharing);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsFilesApp", out bool supportsFilesApp);

			// device family — controls install eligibility on iPhone vs iPad
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsIPhone", out bool supportsIPhone);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsIPad", out bool supportsIPad);

			// disable https requirement
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bDisableHTTPS", out bool disableHTTPS);

			bool useZenStore = false;
			if (config != UnrealTargetConfiguration.Shipping)
			{
				ConfigHierarchy platformGameConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, projectLocation, UnrealTargetPlatform.IOS);
				platformGameConfig.GetBool("/Script/UnrealEd.ProjectPackagingSettings", "bUseZenStore", out useZenStore);
			}

			// bundle display name
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleDisplayName", out string bundleDisplayName);

			// Get Google Support details
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableGoogleSupport", out bool enableGoogleSupport);

			// Write the Google iOS URL Scheme if we need it.
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "GoogleReversedClientId", out string googleReversedClientId);
			enableGoogleSupport = enableGoogleSupport && !String.IsNullOrWhiteSpace(googleReversedClientId);

			// Add remote-notifications as background mode
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableRemoteNotificationsSupport", out bool remoteNotificationsSupported);

			// Add audio as background mode
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsBackgroundAudio", out bool backgroundAudioSupported);

			// Add background fetch as background mode
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableBackgroundFetch", out bool backgroundFetch);

			// UIScene lifecycle adoption. Must match the UE_IOS_SCENE_LIFECYCLE compile define.
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bUseSceneBasedLifecycle", out bool useSceneBasedLifecycle);

			// Get any Location Services permission descriptions added
			ini.GetString("/Script/LocationServicesIOSEditor.LocationServicesIOSSettings", "LocationAlwaysUsageDescription", out string locationAlwaysUsageDescription);
			ini.GetString("/Script/LocationServicesIOSEditor.LocationServicesIOSSettings", "LocationWhenInUseDescription", out string locationWhenInUseDescription);

			// extra plist data
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "AdditionalPlistData", out string extraData);

			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bCustomLaunchscreenStoryboard", out VersionUtilities.CustomLaunchscreenStoryboard);

			// generate the plist file
			StringBuilder text = new();
			text.AppendLine("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
			text.AppendLine("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">");
			text.AppendLine("<plist version=\"1.0\">");
			text.AppendLine("<dict>");
			text.AppendLine("\t<key>CFBundleURLTypes</key>");
			text.AppendLine("\t<array>");
			text.AppendLine("\t\t<dict>");

			text.AppendLine("\t\t\t<key>CFBundleURLName</key>");
			text.AppendLine("\t\t\t<string>com.Epic.Unreal</string>");
			text.AppendLine("\t\t\t<key>CFBundleURLSchemes</key>");
			text.AppendLine("\t\t\t<array>");
			string urlScheme = isUnrealGame ? "UnrealGame" : gameName;
			if (urlScheme.Contains('_', StringComparison.Ordinal))
			{
				string originalURLScheme = urlScheme;
				urlScheme = urlScheme.Replace("_", "", StringComparison.Ordinal);
				logger.LogWarning("Generated CFBundleURLSchemes value '{OriginalURLScheme}' contains underscores, which are not valid in URL schemes. Using '{URLScheme}' instead.", originalURLScheme, urlScheme);
			}
			text.AppendLine(String.Format("\t\t\t\t<string>{0}</string>", urlScheme));
			if (enableGoogleSupport)
			{
				text.AppendLine(String.Format("\t\t\t\t<string>{0}</string>", googleReversedClientId));
			}
			text.AppendLine("\t\t\t</array>");
			text.AppendLine("\t\t</dict>");
			text.AppendLine("\t</array>");
			text.AppendLine("\t<key>UIStatusBarHidden</key>");
			text.AppendLine("\t<true/>");
			text.AppendLine("\t<key>UIFileSharingEnabled</key>");
			text.AppendLine(String.Format("\t<{0}/>", supportsITunesFileSharing ? "true" : "false"));
			if (supportsFilesApp)
			{
				text.AppendLine("\t<key>LSSupportsOpeningDocumentsInPlace</key>");
				text.AppendLine("\t<true/>");
			}

			text.AppendLine("\t<key>CFBundleDisplayName</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", EncodeBundleName(bundleDisplayName, projectName)));

			text.AppendLine("\t<key>UIRequiresFullScreen</key>");
			text.AppendLine("\t<true/>");

			text.AppendLine("\t<key>UIViewControllerBasedStatusBarAppearance</key>");
			text.AppendLine("\t<false/>");
			if (!String.IsNullOrEmpty(interfaceOrientation))
			{
				text.AppendLine(interfaceOrientation);
			}

			text.AppendLine("\t<key>UIRequiredDeviceCapabilities</key>");
			text.AppendLine("\t<array>");
			foreach (string cap in requiredCaps)
			{
				text.AppendLine($"\t\t<string>{cap}</string>\n");
			}
			text.AppendLine("\t</array>");

			text.AppendLine("\t<key>UILaunchStoryboardName</key>");
			text.AppendLine("\t<string>LaunchScreen</string>");

			text.AppendLine("\t<key>UIDeviceFamily</key>");
			text.AppendLine("\t<array>");
			if (supportsIPhone)
			{
				text.AppendLine("\t\t<integer>1</integer>");
			}
			if (supportsIPad)
			{
				text.AppendLine("\t\t<integer>2</integer>");
			}
			text.AppendLine("\t</array>");

			// Support high refresh rates (iPhone only)
			// https://developer.apple.com/documentation/quartzcore/optimizing_promotion_refresh_rates_for_iphone_13_pro_and_ipad_pro
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportHighRefreshRates", out bool supportHighRefreshRates);
			if (supportHighRefreshRates)
			{
				text.AppendLine("\t<key>CADisableMinimumFrameDurationOnPhone</key><true/>");
			}

			// set exempt encryption
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bUsesNonExemptEncryption", out bool usesNonExemptEncryption);
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "ITSEncryptionExportComplianceCode", out string itsEncryptionExportComplianceCode);
			text.AppendLine("\t<key>ITSAppUsesNonExemptEncryption</key>");
			text.AppendLine(String.Format("\t<{0}/>", usesNonExemptEncryption ? "true" : "false"));
			if (usesNonExemptEncryption && !String.IsNullOrWhiteSpace(itsEncryptionExportComplianceCode))
			{
				text.AppendLine("\t<key>ITSEncryptionExportComplianceCode</key>");
				text.AppendLine(String.Format("\t<string>{0}</string>", itsEncryptionExportComplianceCode));
			}

			// declare OS Game Mode support
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bGCSupportsGameMode", out bool gameControllerSupportsGameMode);
			text.AppendLine("\t<key>GCSupportsGameMode</key>");
			text.AppendLine(String.Format("\t<{0}/>", gameControllerSupportsGameMode ? "true" : "false"));
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bLSSupportsGameMode", out bool launchServicesSupportsGameMode);
			text.AppendLine("\t<key>LSSupportsGameMode</key>");
			text.AppendLine(String.Format("\t<{0}/>", launchServicesSupportsGameMode ? "true" : "false"));

			// add location services descriptions if used
			if (!String.IsNullOrWhiteSpace(locationAlwaysUsageDescription))
			{
				text.AppendLine("\t<key>NSLocationAlwaysAndWhenInUseUsageDescription</key>");
				text.AppendLine(String.Format("\t<string>{0}</string>", locationAlwaysUsageDescription));
			}
			if (!String.IsNullOrWhiteSpace(locationWhenInUseDescription))
			{
				text.AppendLine("\t<key>NSLocationWhenInUseUsageDescription</key>");
				text.AppendLine(String.Format("\t<string>{0}</string>", locationWhenInUseDescription));
			}
			// disable HTTPS requirement
			if (disableHTTPS || useZenStore)
			{
				text.AppendLine("\t<key>NSAppTransportSecurity</key>");
				text.AppendLine("\t\t<dict>");
				text.AppendLine("\t\t\t<key>NSAllowsArbitraryLoads</key><true/>");
				text.AppendLine("\t\t\t<key>NSAllowsArbitraryLoadsInWebContent</key><true/>");
				text.AppendLine("\t\t\t<key>NSAllowsLocalNetworking</key><true/>");
				
				if (useZenStore)
				{
					text.AppendLine("\t\t\t<key>NSExceptionDomains</key>");
					text.AppendLine("\t\t\t<dict>");
					text.AppendLine("\t\t\t\t<key>169.245.0.0/16</key>");
					text.AppendLine("\t\t\t\t<dict>");
					text.AppendLine("\t\t\t\t\t<key>NSIncludesSubdomains</key><true/>");
					text.AppendLine("\t\t\t\t\t<key>NSExceptionAllowsInsecureHTTPLoads</key><true/>");
					text.AppendLine("\t\t\t\t</dict>");
					text.AppendLine("\t\t\t</dict>");
				}
				text.AppendLine("\t\t</dict>");
			}

			// add a TVOS setting since they share this file
			text.AppendLine("\t<key>TVTopShelfImage</key>");
			text.AppendLine("\t<dict>");
			text.AppendLine("\t\t<key>TVTopShelfPrimaryImageWide</key>");
			text.AppendLine("\t\t<string>Top Shelf Image Wide</string>");
			text.AppendLine("\t</dict>");

			if (!String.IsNullOrEmpty(extraData))
			{
				extraData = extraData.Replace("\\n", "\n", StringComparison.Ordinal);
				foreach (string line in extraData.Split("\r\n".ToCharArray()))
				{
					if (!String.IsNullOrWhiteSpace(line))
					{
						text.AppendLine("\t" + line);
					}
				}
			}

			// UIScene lifecycle manifest. UIKit only routes scene callbacks when this key is present.
			// Single-window only - UIApplicationSupportsMultipleScenes stays false.
			if (useSceneBasedLifecycle)
			{
				text.AppendLine("\t<key>UIApplicationSceneManifest</key>");
				text.AppendLine("\t<dict>");
				text.AppendLine("\t\t<key>UIApplicationSupportsMultipleScenes</key>");
				text.AppendLine("\t\t<false/>");
				text.AppendLine("\t\t<key>UISceneConfigurations</key>");
				text.AppendLine("\t\t<dict>");
				text.AppendLine("\t\t\t<key>UIWindowSceneSessionRoleApplication</key>");
				text.AppendLine("\t\t\t<array>");
				text.AppendLine("\t\t\t\t<dict>");
				text.AppendLine("\t\t\t\t\t<key>UISceneConfigurationName</key>");
				text.AppendLine("\t\t\t\t\t<string>Default Configuration</string>");
				text.AppendLine("\t\t\t\t\t<key>UISceneDelegateClassName</key>");
				text.AppendLine("\t\t\t\t\t<string>IOSSceneDelegate</string>");
				text.AppendLine("\t\t\t\t</dict>");
				text.AppendLine("\t\t\t</array>");
				text.AppendLine("\t\t</dict>");
				text.AppendLine("\t</dict>");
			}

			// Add remote-notifications as background mode
			if (remoteNotificationsSupported || backgroundFetch || backgroundAudioSupported)
			{
				text.AppendLine("\t<key>UIBackgroundModes</key>");
				text.AppendLine("\t<array>");
				if (backgroundAudioSupported)
				{
					text.AppendLine("\t\t<string>audio</string>");
				}
				if (remoteNotificationsSupported)
				{
					text.AppendLine("\t\t<string>remote-notification</string>");
				}
				if (backgroundFetch)
				{
					text.AppendLine("\t\t<string>fetch</string>");
				}
				text.AppendLine("\t</array>");
			}
			text.AppendLine("</dict>");
			text.AppendLine("</plist>");

			DirectoryReference.CreateDirectory(plistFile.Directory);

			if (upl != null)
			{
				// Allow UPL to modify the plist here
				XDocument xDoc;
				try
				{
					xDoc = XDocument.Parse(text.ToString());
				}
				catch (Exception e)
				{
					throw new BuildException("plist is invalid {0}\n{1}", e, text.ToString());
				}

				xDoc.DocumentType!.InternalSubset = "";
				upl.ProcessPluginNode("None", "iosPListUpdates", "", ref xDoc);
				string result = xDoc.Declaration?.ToString() + "\n" + xDoc.ToString().Replace(
					"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\"[]>",
					"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">",
					StringComparison.Ordinal);
				File.WriteAllText(plistFile.FullName, result);

				text = new StringBuilder(result);
			}

			text = text.Replace("[PROJECT_NAME]", "$(UE_PROJECT_NAME)");

			File.WriteAllText(plistFile.FullName, text.ToString());
		}

		private static readonly Lock s_generateIOSPListLock = new();

		public static bool GenerateIOSPList(FileReference? projectFile, UnrealTargetConfiguration config, string projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, string inEngineDir, string appDirectory, UnrealPluginLanguage? upl, string? bundleID, bool buildAsFramework, ILogger logger)
		{
			lock (s_generateIOSPListLock) // Needs to be protected because multiple configs are built in parallel
			{
				if (AppleExports.CreatingAppOnWindows(projectFile))
				{
					return AppleOnWindowsAppMaker.GenerateLegacyIOSPList(projectFile, projectDirectory, isUnrealGame, gameName, isClient, projectName, inEngineDir, appDirectory, upl, bundleID, buildAsFramework, logger);
				}
				
				// get the settings from the ini file
				// plist replacements
				DirectoryReference? dirRef = isUnrealGame ? (!String.IsNullOrEmpty(UnrealBuildTool.GetRemoteIniPath()) ? new DirectoryReference(UnrealBuildTool.GetRemoteIniPath()!) : null) : new DirectoryReference(projectDirectory);

				// generate the Info.plist for future use
				string buildDirectory = projectDirectory + "/Build/IOS";
				string intermediateDirectory = projectDirectory + "/Intermediate/IOS";
				string plistFile = intermediateDirectory + "/" + gameName + "-Info.plist";
				;
				projectName = !String.IsNullOrEmpty(projectName) ? projectName : gameName;
				VersionUtilities.BuildDirectory = buildDirectory;
				VersionUtilities.GameName = gameName;

				WritePlistFile(new FileReference(plistFile), dirRef, upl, config, gameName, isUnrealGame, projectName, logger);

				if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac && !buildAsFramework)
				{
					// need to make sure touching this plist is in the same lock as FinalizeAppWithXcode()
					string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_XcodeBuild", Unreal.RootDirectory);
					using (SingleInstanceMutex.Acquire(mutexName))
					{
						FileReference finalPlistFile;
						finalPlistFile = new FileReference($"{projectDirectory}/Build/IOS/UBTGenerated/Info.Template.plist");

						DirectoryReference.CreateDirectory(finalPlistFile.Directory);
						// @todo: writeifdifferent is better
						FileReference.Delete(finalPlistFile);
						File.Copy(plistFile, finalPlistFile.FullName);
					}
				}

				return true;
			}
		}

		public static VersionNumber? GetSdkVersion(TargetReceipt receipt)
		{
			VersionNumber? sdkVersion = null;
			if (receipt != null)
			{
				ReceiptProperty? sdkVersionProperty = receipt.AdditionalProperties.FirstOrDefault(x => x.Name == "SDK");
				if (sdkVersionProperty != null)
				{
					_ = VersionNumber.TryParse(sdkVersionProperty.Value, out sdkVersion);
				}
			}
			return sdkVersion;
		}

		public static bool GetCompileAsDll(TargetReceipt? receipt)
		{
			if (receipt != null)
			{
				ReceiptProperty? compileAsDllProperty = receipt.AdditionalProperties.FirstOrDefault(x => x.Name == "CompileAsDll");
				if (compileAsDllProperty != null && compileAsDllProperty.Value == "true")
				{
					return true;
				}
			}
			return false;
		}

		public bool GeneratePList(FileReference projectFile, UnrealTargetConfiguration config, string projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, string inEngineDir, string appDirectory, TargetReceipt receipt)
		{
			List<string> uplScripts = CollectPluginDataPaths(receipt.AdditionalProperties, Logger);
			bool buildAsFramework = GetCompileAsDll(receipt);
			return GeneratePList(projectFile, config, projectDirectory, isUnrealGame, gameName, isClient, projectName, inEngineDir, appDirectory, uplScripts, "", buildAsFramework);
		}

		public virtual bool GeneratePList(FileReference? projectFile, UnrealTargetConfiguration config, string projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, string inEngineDir, string appDirectory, List<string> uplScripts, string? bundleID, bool buildAsFramework)
		{
			// remember name with -IOS-Shipping, etc
			// string ExeName = GameName;

			// strip out the markup
			gameName = gameName.Split("-".ToCharArray())[0];

			List<(string UEArch, string NativeArch)> projectArches = [("None", "None")];

			string uplBuildDir = Path.Combine(projectDirectory, "Intermediate", "IOS", "UPLBuild");

			if(AppleExports.CreatingAppOnWindows(projectFile))
			{
				// get the receipt
				if (isUnrealGame)
				{
					//               ReceiptFilename = TargetReceipt.GetDefaultPath(Unreal.EngineDirectory, "UnrealGame", UnrealTargetPlatform.IOS, Config, "");
					uplBuildDir = Path.Combine(Unreal.EngineDirectory.ToString(), "Intermediate", "IOS-Deploy", "UnrealGame", config.ToString(), "Payload", "UnrealGame.app");
				}
				else
				{
					//                ReceiptFilename = TargetReceipt.GetDefaultPath(new DirectoryReference(ProjectDirectory), GameName, UnrealTargetPlatform.IOS, Config, "");
					uplBuildDir = appDirectory;//Path.Combine(ProjectDirectory, "Binaries", "IOS", "Payload", ProjectName + ".app");
				}
			}
			else
			{
				Directory.CreateDirectory(uplBuildDir);
			}

			string relativeEnginePath = Unreal.EngineDirectory.MakeRelativeTo(DirectoryReference.GetCurrentDirectory());

			UnrealPluginLanguage upl = new(projectFile, uplScripts, projectArches, null, UnrealTargetPlatform.IOS, Logger);

			// Passing in true for distribution is not ideal here but given the way that ios packaging happens and this call chain it seems unavoidable for now, maybe there is a way to correctly pass it in that I can't find?
			upl.Init(projectArches.Select(x => x.NativeArch), true, relativeEnginePath, uplBuildDir, projectDirectory, config.ToString(), false);

			return GenerateIOSPList(projectFile, config, projectDirectory, isUnrealGame, gameName, isClient, projectName, inEngineDir, appDirectory, upl, bundleID, buildAsFramework, Logger);
		}

		public bool PrepForUATPackageOrDeploy(UnrealTargetConfiguration config, FileReference projectFile, string inProjectName, string inProjectDirectory, FileReference executable, string inEngineDir, bool createStubIPA, TargetReceipt receipt)
		{
			List<string> uplScripts = CollectPluginDataPaths(receipt.AdditionalProperties, Logger);
			bool buildAsFramework = GetCompileAsDll(receipt);
			return PrepForUATPackageOrDeploy(config, projectFile, inProjectName, inProjectDirectory, executable, inEngineDir, createStubIPA, uplScripts, "", buildAsFramework);
		}

		public bool PrepForUATPackageOrDeploy(UnrealTargetConfiguration config, FileReference? projectFile, string inProjectName, string inProjectDirectory, FileReference executable, string inEngineDir, bool createStubIPA, List<string> uplScripts, string? bundleID, bool buildAsFramework)
		{
			if (BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac)
			{
				throw new BuildException("UEDeployIOS.PrepForUATPackageOrDeploy only supports running on the Mac");
			}

			// If we are building as a framework, we don't need to do all of this.
			if (buildAsFramework)
			{
				return false;
			}

			string subDir = GetTargetPlatformName();

			bool isUnrealGame = executable.FullName.Contains("UnrealGame", StringComparison.Ordinal);
			DirectoryReference binaryPath = executable.Directory!;
			string gameExeName = executable.GetFileName();
			string gameName = isUnrealGame ? "UnrealGame" : gameExeName.Split("-".ToCharArray())[0];
			string payloadDirectory = binaryPath + "/Payload";
			string appDirectory = payloadDirectory + "/" + gameName + ".app";

			if (AppleExports.CreatingAppOnWindows(projectFile))
			{
				return AppleOnWindowsAppMaker.PrepareForUAT(this, config, projectFile, inProjectName, inProjectDirectory, inEngineDir, createStubIPA, uplScripts, bundleID, buildAsFramework, binaryPath, payloadDirectory, appDirectory, subDir, isUnrealGame, gameExeName, gameName, Logger, GetTargetPlatformName());
			}

			Logger.LogInformation("Generating plist (only step needed when deploying using Xcode)");
			appDirectory = binaryPath + "/" + gameExeName + ".app";
			GeneratePList(projectFile, config, inProjectDirectory, isUnrealGame, gameExeName, false, inProjectName, inEngineDir, appDirectory, uplScripts, bundleID, buildAsFramework);

			return false;
		}

		public override bool PrepTargetForDeployment(TargetReceipt receipt)
		{
			List<string> uplScripts = CollectPluginDataPaths(receipt.AdditionalProperties, Logger);
			bool buildAsFramework = GetCompileAsDll(receipt);
			return PrepTargetForDeployment(receipt.ProjectFile, receipt.TargetName, receipt.BuildProducts.First(x => x.Type == BuildProductType.Executable).Path, receipt.Configuration, uplScripts, false, "", buildAsFramework);
		}

		public bool PrepTargetForDeployment(FileReference? projectFile, string targetName, FileReference executable, UnrealTargetConfiguration configuration, List<string> uplScripts, bool createStubIPA, string? bundleID, bool buildAsFramework)
		{
			string gameName = targetName;
			string projectDirectory = (DirectoryReference.FromFile(projectFile) ?? Unreal.EngineDirectory).FullName;
			bool isUnrealGame = gameName.Contains("UnrealGame", StringComparison.Ordinal);

			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac && Environment.GetEnvironmentVariable("UBT_NO_POST_DEPLOY") != "true")
			{
				return PrepForUATPackageOrDeploy(configuration, projectFile, gameName, projectDirectory, executable, "../../Engine", createStubIPA, uplScripts, bundleID, buildAsFramework);
			}
			else
			{
				// @todo tvos merge: This used to copy the bundle back - where did that code go? It needs to be fixed up for TVOS directories
				GeneratePList(projectFile, configuration, projectDirectory, isUnrealGame, gameName, false, (projectFile == null) ? "" : Path.GetFileNameWithoutExtension(projectFile.FullName), "../../Engine", "", uplScripts, bundleID, buildAsFramework);
			}
			return true;
		}

		public static List<string> CollectPluginDataPaths(List<ReceiptProperty> receiptProperties, ILogger logger)
		{
			List<string> pluginExtras = [];
			if (receiptProperties == null)
			{
				logger.LogInformation("Receipt is NULL");
				//Logger.LogInformation("Receipt is NULL");
				return pluginExtras;
			}

			// collect plugin extra data paths from target receipt
			IEnumerable<ReceiptProperty> results = receiptProperties.Where(x => x.Name == "IOSPlugin");
			foreach (ReceiptProperty property in results)
			{
				// Keep only unique paths
				string pluginPath = property.Value;
				if (pluginExtras.FirstOrDefault(x => x == pluginPath) == null)
				{
					pluginExtras.Add(pluginPath);
					logger.LogInformation("IOSPlugin: {PluginPath}", pluginPath);
				}
			}
			return pluginExtras;
		}
	}
}
