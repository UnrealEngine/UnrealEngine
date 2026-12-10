// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Helper class to make Apple apps on Windows.
	/// It contains most of the functionality that used to exist as "Legacy Xcode".
	/// </summary>
	class AppleOnWindowsAppMaker
	{
		public static bool GenerateLegacyIOSPList(FileReference? projectFile, string projectDirectory, bool isUnrealGame, string gameName,
			bool isClient, string projectName, string inEngineDir, string appDirectory, UnrealPluginLanguage? upl, string? bundleID,
			bool buildAsFramework, ILogger logger)
		{
			// generate the Info.plist for future use
			string buildDirectory = projectDirectory + "/Build/IOS";
			string intermediateDirectory = (isUnrealGame ? inEngineDir : projectDirectory) + "/Intermediate/IOS";
			string plistFile = intermediateDirectory + "/" + gameName + "-Info.plist";
			projectName = !String.IsNullOrEmpty(projectName) ? projectName : gameName;
			UEDeployIOS.VersionUtilities.BuildDirectory = buildDirectory;
			UEDeployIOS.VersionUtilities.GameName = gameName;

			// read the old file
			string oldPListData = File.Exists(plistFile) ? File.ReadAllText(plistFile) : "";

			// get the settings from the ini file
			// plist replacements
			DirectoryReference? dirRef = isUnrealGame
				? (!String.IsNullOrEmpty(UnrealBuildTool.GetRemoteIniPath()) ? new DirectoryReference(UnrealBuildTool.GetRemoteIniPath()!) : null)
				: new DirectoryReference(projectDirectory);
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, dirRef, UnrealTargetPlatform.IOS);

			// orientations
			string interfaceOrientation = "";
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "PreferredLandscapeOrientation", out string preferredLandscapeOrientation);

			string supportedOrientations = "";
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsPortraitOrientation", out bool supportsPortrait);
			supportedOrientations += supportsPortrait ? "\t\t<string>UIInterfaceOrientationPortrait</string>\n" : "";

			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsUpsideDownOrientation", out bool supportsUpsideDown);
			supportedOrientations += supportsUpsideDown ? "\t\t<string>UIInterfaceOrientationPortraitUpsideDown</string>\n" : "";

			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsLandscapeLeftOrientation", out bool supportsLandscapeLeft);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsLandscapeRightOrientation", out bool supportsLandscapeRight);

			if (supportsLandscapeLeft && supportsLandscapeRight)
			{
				// if both landscape orientations are present, set the UIInterfaceOrientation key
				// in the orientation list, the preferred orientation should be first
				if (preferredLandscapeOrientation == "LandscapeLeft")
				{
					interfaceOrientation = "\t<key>UIInterfaceOrientation</key>\n\t<string>UIInterfaceOrientationLandscapeLeft</string>\n";
					supportedOrientations +=
						"\t\t<string>UIInterfaceOrientationLandscapeLeft</string>\n\t\t<string>UIInterfaceOrientationLandscapeRight</string>\n";
				}
				else
				{
					// by default, landscape right is the preferred orientation - Apple's UI guidlines
					interfaceOrientation = "\t<key>UIInterfaceOrientation</key>\n\t<string>UIInterfaceOrientationLandscapeRight</string>\n";
					supportedOrientations +=
						"\t\t<string>UIInterfaceOrientationLandscapeRight</string>\n\t\t<string>UIInterfaceOrientationLandscapeLeft</string>\n";
				}
			}
			else
			{
				// max one landscape orientation is supported
				supportedOrientations += supportsLandscapeRight ? "\t\t<string>UIInterfaceOrientationLandscapeRight</string>\n" : "";
				supportedOrientations += supportsLandscapeLeft ? "\t\t<string>UIInterfaceOrientationLandscapeLeft</string>\n" : "";
			}

			// ITunes file sharing
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsITunesFileSharing", out bool supportsITunesFileSharing);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsFilesApp", out bool supportsFilesApp);

			// device family — controls install eligibility on iPhone vs iPad
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsIPhone", out bool supportsIPhone);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsIPad", out bool supportsIPad);
			
			// bundle display name
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleDisplayName", out string bundleDisplayName);

			// bundle identifier
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleIdentifier", out string bundleIdentifier);
			if (!String.IsNullOrEmpty(bundleID))
			{
				bundleIdentifier = bundleID; // overriding bundle ID
			}

			// bundle name
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleName", out string bundleName);

			// disable https requirement
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bDisableHTTPS", out bool disableHTTPS);

			// short version string
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "VersionInfo", out string bundleShortVersion);

			// required capabilities (arm64 always required)
			string requiredCaps = "\t\t<string>arm64</string>\n";

			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsMetal", out bool supportsMetal);
			requiredCaps += supportsMetal ? "\t\t<string>metal</string>\n" : "";

			// minimum iOS version
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "MinimumiOSVersion", out string minVersionSetting);
			string minVersion = UEDeployIOS.GetMinimumOSVersion(minVersionSetting, logger);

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

			// UIScene lifecycle adoption. Must match the UE_IOS_SCENE_LIFECYCLE compile define and the
			// equivalent block in UEDeployIOS.WritePlistFile.
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bUseSceneBasedLifecycle", out bool useSceneBasedLifecycle);

			// Get any Location Services permission descriptions added
			ini.GetString("/Script/LocationServicesIOSEditor.LocationServicesIOSSettings", "LocationAlwaysUsageDescription",
				out string locationAlwaysUsageDescription);
			ini.GetString("/Script/LocationServicesIOSEditor.LocationServicesIOSSettings", "LocationWhenInUseDescription",
				out string locationWhenInUseDescription);

			// extra plist data
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "AdditionalPlistData", out string extraData);

			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bCustomLaunchscreenStoryboard",
				out UEDeployIOS.VersionUtilities.CustomLaunchscreenStoryboard);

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
			text.AppendLine("\t<key>CFBundleDevelopmentRegion</key>");
			text.AppendLine("\t<string>English</string>");
			text.AppendLine("\t<key>CFBundleDisplayName</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", UEDeployIOS.EncodeBundleName(bundleDisplayName, projectName)));
			text.AppendLine("\t<key>CFBundleExecutable</key>");
			string bundleExecutable = isUnrealGame ? (isClient ? "UnrealClient" : "UnrealGame") : (isClient ? gameName + "Client" : gameName);
			text.AppendLine(String.Format("\t<string>{0}</string>", bundleExecutable));
			text.AppendLine("\t<key>CFBundleIdentifier</key>");
			string sanitizedBundleIdentifier = bundleIdentifier
				.Replace("[PROJECT_NAME]", projectName, StringComparison.Ordinal)
				.Replace("_", "", StringComparison.Ordinal);
			text.AppendLine(String.Format("\t<string>{0}</string>", sanitizedBundleIdentifier));
			text.AppendLine("\t<key>CFBundleInfoDictionaryVersion</key>");
			text.AppendLine("\t<string>6.0</string>");
			text.AppendLine("\t<key>CFBundleName</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", UEDeployIOS.EncodeBundleName(bundleName, projectName)));
			text.AppendLine("\t<key>CFBundlePackageType</key>");
			text.AppendLine("\t<string>APPL</string>");
			text.AppendLine("\t<key>CFBundleSignature</key>");
			text.AppendLine("\t<string>????</string>");
			text.AppendLine("\t<key>CFBundleVersion</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", UEDeployIOS.VersionUtilities.UpdateBundleVersion(oldPListData)));
			text.AppendLine("\t<key>CFBundleShortVersionString</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", bundleShortVersion));
			text.AppendLine("\t<key>LSRequiresIPhoneOS</key>");
			text.AppendLine("\t<true/>");
			text.AppendLine("\t<key>UIStatusBarHidden</key>");
			text.AppendLine("\t<true/>");
			text.AppendLine("\t<key>UIFileSharingEnabled</key>");
			text.AppendLine(String.Format("\t<{0}/>", supportsITunesFileSharing ? "true" : "false"));
			if (supportsFilesApp)
			{
				text.AppendLine("\t<key>LSSupportsOpeningDocumentsInPlace</key>");
				text.AppendLine("\t<true/>");
			}

			text.AppendLine("\t<key>UIRequiresFullScreen</key>");
			text.AppendLine("\t<true/>");
			text.AppendLine("\t<key>UIViewControllerBasedStatusBarAppearance</key>");
			text.AppendLine("\t<false/>");
			if (!String.IsNullOrEmpty(interfaceOrientation))
			{
				text.AppendLine(interfaceOrientation);
			}

			text.AppendLine("\t<key>UISupportedInterfaceOrientations</key>");
			text.AppendLine("\t<array>");
			foreach (string line in supportedOrientations.Split("\r\n".ToCharArray()))
			{
				if (!String.IsNullOrWhiteSpace(line))
				{
					text.AppendLine(line);
				}
			}

			text.AppendLine("\t</array>");
			text.AppendLine("\t<key>UIRequiredDeviceCapabilities</key>");
			text.AppendLine("\t<array>");
			foreach (string line in requiredCaps.Split("\r\n".ToCharArray()))
			{
				if (!String.IsNullOrWhiteSpace(line))
				{
					text.AppendLine(line);
				}
			}
			text.AppendLine("\t</array>");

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
			
			text.AppendLine("\t<key>CFBundleIcons</key>");
			text.AppendLine("\t<dict>");
			text.AppendLine("\t\t<key>CFBundlePrimaryIcon</key>");
			text.AppendLine("\t\t<dict>");
			text.AppendLine("\t\t\t<key>CFBundleIconFiles</key>");
			text.AppendLine("\t\t\t<array>");
			text.AppendLine("\t\t\t\t<string>AppIcon60x60</string>");
			text.AppendLine("\t\t\t</array>");
			text.AppendLine("\t\t\t<key>CFBundleIconName</key>");
			text.AppendLine("\t\t\t<string>AppIcon</string>");
			text.AppendLine("\t\t\t<key>UIPrerenderedIcon</key>");
			text.AppendLine("\t\t\t<true/>");
			text.AppendLine("\t\t</dict>");
			text.AppendLine("\t</dict>");
			text.AppendLine("\t<key>CFBundleIcons~ipad</key>");
			text.AppendLine("\t<dict>");
			text.AppendLine("\t\t<key>CFBundlePrimaryIcon</key>");
			text.AppendLine("\t\t<dict>");
			text.AppendLine("\t\t\t<key>CFBundleIconFiles</key>");
			text.AppendLine("\t\t\t<array>");
			text.AppendLine("\t\t\t\t<string>AppIcon60x60</string>");
			text.AppendLine("\t\t\t\t<string>AppIcon76x76</string>");
			text.AppendLine("\t\t\t</array>");
			text.AppendLine("\t\t\t<key>CFBundleIconName</key>");
			text.AppendLine("\t\t\t<string>AppIcon</string>");
			text.AppendLine("\t\t\t<key>UIPrerenderedIcon</key>");
			text.AppendLine("\t\t\t<true/>");
			text.AppendLine("\t\t</dict>");
			text.AppendLine("\t</dict>");
			text.AppendLine("\t<key>UILaunchStoryboardName</key>");
			text.AppendLine("\t<string>LaunchScreen</string>");

			if (File.Exists(DirectoryReference.FromFile(projectFile) + "/Build/IOS/Resources/Interface/LaunchScreen.storyboard") &&
			    UEDeployIOS.VersionUtilities.CustomLaunchscreenStoryboard)
			{
				string launchStoryboard = DirectoryReference.FromFile(projectFile) + "/Build/IOS/Resources/Interface/LaunchScreen.storyboard";

				if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
				{
					string outputStoryboard = launchStoryboard + "c";
					string argsStoryboard = "--compile " + outputStoryboard + " " + launchStoryboard;
					string stdOutLaunchScreen = Utils.RunLocalProcessAndReturnStdOut("ibtool", argsStoryboard, logger);

					logger.LogInformation("LaunchScreen Storyboard compilation results : {Results}", stdOutLaunchScreen);
				}
				else
				{
					logger.LogWarning("Custom Launchscreen compilation storyboard only compatible on Mac for now");
				}
			}

			// Support high refresh rates (iPhone only)
			// https://developer.apple.com/documentation/quartzcore/optimizing_promotion_refresh_rates_for_iphone_13_pro_and_ipad_pro
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportHighRefreshRates", out bool supportHighRefreshRates);
			if (supportHighRefreshRates)
			{
				text.AppendLine("\t<key>CADisableMinimumFrameDurationOnPhone</key><true/>");
			}

			text.AppendLine("\t<key>CFBundleSupportedPlatforms</key>");
			text.AppendLine("\t<array>");
			text.AppendLine("\t\t<string>iPhoneOS</string>");
			text.AppendLine("\t</array>");
			text.AppendLine("\t<key>MinimumOSVersion</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", minVersion));
			// disable exempt encryption
			text.AppendLine("\t<key>ITSAppUsesNonExemptEncryption</key>");
			text.AppendLine("\t<false/>");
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
			if (disableHTTPS)
			{
				text.AppendLine("\t<key>NSAppTransportSecurity</key>");
				text.AppendLine("\t\t<dict>");
				text.AppendLine("\t\t\t<key>NSAllowsArbitraryLoads</key><true/>");
				text.AppendLine("\t\t</dict>");
			}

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

			// write the iCloud container identifier, if present in the old file
			if (!String.IsNullOrEmpty(oldPListData))
			{
				int index = oldPListData.IndexOf("ICloudContainerIdentifier", StringComparison.Ordinal);
				if (index > 0)
				{
					index = oldPListData.IndexOf("<string>", index, StringComparison.Ordinal) + 8;
					int length = oldPListData.IndexOf("</string>", index, StringComparison.Ordinal) - index;
					string iCloudContainerIdentifier = oldPListData.Substring(index, length);
					text.AppendLine("\t<key>ICloudContainerIdentifier</key>");
					text.AppendLine(String.Format("\t<string>{0}</string>", iCloudContainerIdentifier));
				}
			}

			text.AppendLine("</dict>");
			text.AppendLine("</plist>");

			// Create the intermediate directory if needed
			if (!Directory.Exists(intermediateDirectory))
			{
				Directory.CreateDirectory(intermediateDirectory);
			}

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
				File.WriteAllText(plistFile, result);

				text = new StringBuilder(result);
			}

			File.WriteAllText(plistFile, text.ToString());

			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac && !buildAsFramework)
			{
				if (!Directory.Exists(appDirectory))
				{
					Directory.CreateDirectory(appDirectory);
				}

				File.WriteAllText(appDirectory + "/Info.plist", text.ToString());
			}

			return true;
		}

		private static void SafeFileCopy(FileInfo sourceFile, string destinationPath, bool overwrite)
		{
			FileInfo di = new(destinationPath);
			if (di.Exists && overwrite)
			{
				di.IsReadOnly = false;
				di.Delete();
			}

			Directory.CreateDirectory(Path.GetDirectoryName(destinationPath)!);
			sourceFile.CopyTo(destinationPath, overwrite);

			FileInfo di2 = new(destinationPath);
			if (di2.Exists)
			{
				di2.IsReadOnly = false;
			}
		}

		private static void CopyFiles(string sourceDirectory, string destinationDirectory, string targetFiles, bool overwrite = false)
		{
			DirectoryInfo sourceFolderInfo = new(sourceDirectory);
			if (sourceFolderInfo.Exists)
			{
				FileInfo[] sourceFiles = sourceFolderInfo.GetFiles(targetFiles);
				foreach (FileInfo sourceFile in sourceFiles)
				{
					string destinationPath = Path.Combine(destinationDirectory, sourceFile.Name);
					SafeFileCopy(sourceFile, destinationPath, overwrite);
				}
			}
		}

		private static void CopyAllProvisions(string provisionDir, ILogger logger)
		{
			try
			{
				FileInfo destFileInfo;
				if (!Directory.Exists(provisionDir))
				{
					throw new DirectoryNotFoundException(String.Format("Provision Directory {0} not found.", provisionDir), null);
				}

				string localProvisionFolder = AppleExports.GetProvisionDirectory().FullName;
				if (!Directory.Exists(localProvisionFolder))
				{
					logger.LogDebug("Local Provision Folder {LocalProvisionFolder} not found, attempting to create...", localProvisionFolder);
					Directory.CreateDirectory(localProvisionFolder);
					if (Directory.Exists(localProvisionFolder))
					{
						logger.LogDebug("Local Provision Folder {LocalProvisionFolder} created successfully.", localProvisionFolder);
					}
					else
					{
						throw new DirectoryNotFoundException(String.Format("Local Provision Folder {0} could not be created.", localProvisionFolder),
							null);
					}
				}

				foreach (string provision in Directory.EnumerateFiles(provisionDir, "*.mobileprovision", SearchOption.AllDirectories))
				{
					string localProvisionFile = Path.Combine(localProvisionFolder, Path.GetFileName(provision));
					bool localFileExists = File.Exists(localProvisionFile);
					if (!localFileExists || File.GetLastWriteTime(localProvisionFile) < File.GetLastWriteTime(provision))
					{
						if (localFileExists)
						{
							destFileInfo = new FileInfo(localProvisionFile);
							destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
						}

						File.Copy(provision, localProvisionFile, true);
						destFileInfo = new FileInfo(localProvisionFile);
						destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
					}
				}
			}
			catch (Exception ex)
			{
				logger.LogError("{Message}", ex.ToString());
				throw;
			}
		}

		private static void CopyCloudResources(string inEngineDir, string appDirectory)
		{
			CopyFiles(inEngineDir + "/Build/IOS/Cloud", appDirectory, "*.*", true);
		}

		private static void CopyCustomLaunchScreenResources(string inEngineDir, string appDirectory, string buildDirectory, ILogger logger)
		{
			if (Directory.Exists(buildDirectory + "/Resources/Interface/LaunchScreen.storyboardc"))
			{
				CopyFolder(buildDirectory + "/Resources/Interface/LaunchScreen.storyboardc", appDirectory + "/LaunchScreen.storyboardc", true);
				CopyFiles(buildDirectory + "/Resources/Interface/Assets", appDirectory, "*", true);
			}
			else
			{
				logger.LogWarning(
					"Custom LaunchScreen Storyboard is checked but no compiled Storyboard could be found. Custom Storyboard compilation is only Mac compatible for now. Fallback to default Launchscreen");
				CopyStandardLaunchScreenResources(inEngineDir, appDirectory, buildDirectory);
			}
		}

		private static void CopyFolder(string sourceDirectory, string destinationDirectory, bool overwrite = false,
			UEDeployIOS.FilenameFilter? filter = null)
		{
			Directory.CreateDirectory(destinationDirectory);
			RecursiveFolderCopy(new DirectoryInfo(sourceDirectory), new DirectoryInfo(destinationDirectory), overwrite, filter);
		}

		private static void RecursiveFolderCopy(DirectoryInfo sourceFolderInfo, DirectoryInfo destFolderInfo, bool overwrite = false,
			UEDeployIOS.FilenameFilter? filter = null)
		{
			foreach (FileInfo sourceFileInfo in sourceFolderInfo.GetFiles())
			{
				string destinationPath = Path.Combine(destFolderInfo.FullName, sourceFileInfo.Name);
				if (filter != null && !filter(destinationPath))
				{
					continue;
				}

				SafeFileCopy(sourceFileInfo, destinationPath, overwrite);
			}

			foreach (DirectoryInfo sourceSubFolderInfo in sourceFolderInfo.GetDirectories())
			{
				string destFolderName = Path.Combine(destFolderInfo.FullName, sourceSubFolderInfo.Name);
				Directory.CreateDirectory(destFolderName);
				RecursiveFolderCopy(sourceSubFolderInfo, new DirectoryInfo(destFolderName), overwrite);
			}
		}

		private static void CopyStandardLaunchScreenResources(string inEngineDir, string appDirectory, string buildDirectory)
		{
			CopyFolder(inEngineDir + "/Build/IOS/Resources/Interface/LaunchScreen.storyboardc", appDirectory + "/LaunchScreen.storyboardc", true);

			if (File.Exists(buildDirectory + "/Resources/Graphics/LaunchScreenIOS.png"))
			{
				CopyFiles(buildDirectory + "/Resources/Graphics", appDirectory, "LaunchScreenIOS.png", true);
			}
			else
			{
				CopyFiles(inEngineDir + "/Build/IOS/Resources/Graphics", appDirectory, "LaunchScreenIOS.png", true);
			}
		}

		private static void CopyLaunchScreenResources(string inEngineDir, string appDirectory, string buildDirectory, ILogger logger)
		{
			if (UEDeployIOS.VersionUtilities.CustomLaunchscreenStoryboard)
			{
				CopyCustomLaunchScreenResources(inEngineDir, appDirectory, buildDirectory, logger);
			}
			else
			{
				CopyStandardLaunchScreenResources(inEngineDir, appDirectory, buildDirectory);
			}

			if (!File.Exists(appDirectory + "/LaunchScreen.storyboardc/LaunchScreen.nib"))
			{
				logger.LogError("Launchscreen.storyboard ViewController needs an ID named LaunchScreen");
			}
		}

		public static bool PrepareForUAT(UEDeployIOS deployContext, UnrealTargetConfiguration config, FileReference? projectFile, string inProjectName,
			string inProjectDirectory, string inEngineDir, bool createStubIPA, List<string> uplScripts, string? bundleID,
			bool buildAsFramework, DirectoryReference binaryPath, string payloadDirectory, string appDirectory, string subDir, bool isUnrealGame,
			string gameExeName, string gameName, ILogger logger, string targetPlatformName)
		{
			DirectoryReference mobileProvisionDirRef = AppleExports.GetProvisionDirectory();

			string cookedContentDirectory = appDirectory + "/cookeddata";
			string buildDirectory = inProjectDirectory + "/Build/" + subDir;
			string buildDirectory_NFL = inProjectDirectory + "/Restricted/NotForLicensees/Build/" + subDir;

			DirectoryReference.CreateDirectory(binaryPath);
			Directory.CreateDirectory(payloadDirectory);
			Directory.CreateDirectory(appDirectory);
			Directory.CreateDirectory(buildDirectory);
			Directory.CreateDirectory(AppleExports.GetProvisionDirectory().FullName);

			// create the entitlements file

			// delete some old files if they exist
			if (Directory.Exists(appDirectory + "/_CodeSignature"))
			{
				Directory.Delete(appDirectory + "/_CodeSignature", true);
			}

			if (File.Exists(appDirectory + "/CustomResourceRules.plist"))
			{
				File.Delete(appDirectory + "/CustomResourceRules.plist");
			}

			if (File.Exists(appDirectory + "/embedded.mobileprovision"))
			{
				File.Delete(appDirectory + "/embedded.mobileprovision");
			}

			if (File.Exists(appDirectory + "/PkgInfo"))
			{
				File.Delete(appDirectory + "/PkgInfo");
			}

			// install the provision
			FileInfo destFileInfo;
			// always look for provisions in the IOS dir, even for TVOS
			string provisionWithPrefix = inEngineDir + "/Build/IOS/UnrealGame.mobileprovision";

			string projectProvision = inProjectName + ".mobileprovision";
			if (File.Exists(Path.Combine(buildDirectory, projectProvision)))
			{
				provisionWithPrefix = Path.Combine(buildDirectory, projectProvision);
			}
			else
			{
				if (File.Exists(Path.Combine(buildDirectory_NFL, projectProvision)))
				{
					provisionWithPrefix = Path.Combine(buildDirectory_NFL, buildDirectory, projectProvision);
				}
				else if (!File.Exists(provisionWithPrefix))
				{
					provisionWithPrefix = Path.Combine(inEngineDir, "Restricted/NotForLicensees/Build", subDir, "UnrealGame.mobileprovision");
				}
			}

			if (File.Exists(provisionWithPrefix))
			{
				Directory.CreateDirectory(mobileProvisionDirRef.FullName);

				string projectProvisionPath = DirectoryReference.Combine(mobileProvisionDirRef, projectProvision).FullName;
				if (File.Exists(projectProvisionPath))
				{
					destFileInfo = new FileInfo(projectProvisionPath);
					destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
				}

				File.Copy(provisionWithPrefix, projectProvisionPath, true);
				destFileInfo = new FileInfo(projectProvisionPath);
				destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
			}

			if (!File.Exists(provisionWithPrefix) || Unreal.IsBuildMachine())
			{
				// copy all provisions from the game directory, the engine directory, notforlicensees directory, and, if defined, the ProvisionDirectory.
				CopyAllProvisions(buildDirectory, logger);
				CopyAllProvisions(inEngineDir + "/Build/IOS", logger);
				string? provisionDirectory = Environment.GetEnvironmentVariable("ProvisionDirectory");
				if (!String.IsNullOrWhiteSpace(provisionDirectory))
				{
					CopyAllProvisions(provisionDirectory, logger);
				}
			}

			// install the distribution provision
			provisionWithPrefix = inEngineDir + "/Build/IOS/UnrealGame_Distro.mobileprovision";
			string projectDistroProvision = inProjectName + "_Distro.mobileprovision";
			if (File.Exists(Path.Combine(buildDirectory, projectDistroProvision)))
			{
				provisionWithPrefix = Path.Combine(buildDirectory, projectDistroProvision);
			}
			else
			{
				if (File.Exists(Path.Combine(buildDirectory_NFL, projectDistroProvision)))
				{
					provisionWithPrefix = Path.Combine(buildDirectory_NFL, projectDistroProvision);
				}
				else if (!File.Exists(provisionWithPrefix))
				{
					provisionWithPrefix = Path.Combine(inEngineDir, "Restricted/NotForLicensees/Build", subDir, "UnrealGame_Distro.mobileprovision");
				}
			}

			if (File.Exists(provisionWithPrefix))
			{
				Directory.CreateDirectory(mobileProvisionDirRef.FullName);

				string inProjectProvisionPath = DirectoryReference.Combine(mobileProvisionDirRef, inProjectName, "_Distro.mobileprovision").FullName;
				if (File.Exists(inProjectProvisionPath))
				{
					destFileInfo = new FileInfo(inProjectProvisionPath);
					destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
				}

				File.Copy(provisionWithPrefix, inProjectProvisionPath, true);
				destFileInfo = new FileInfo(inProjectProvisionPath);
				destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
			}

			deployContext.GeneratePList(projectFile, config, inProjectDirectory, isUnrealGame, gameExeName, false, inProjectName, inEngineDir, appDirectory, uplScripts, bundleID, buildAsFramework);

			// ensure the destination is writable
			if (File.Exists(appDirectory + "/" + gameName))
			{
				FileInfo gameFileInfo = new(appDirectory + "/" + gameName);
				gameFileInfo.Attributes &= ~FileAttributes.ReadOnly;
			}

			// copy the GameName binary
			File.Copy(binaryPath + "/" + gameExeName, appDirectory + "/" + gameName, true);

			//tvos support
			if (subDir == targetPlatformName)
			{
				string buildDirectoryFortvOS = inProjectDirectory + "/Build/IOS";
				CopyLaunchScreenResources(inEngineDir, appDirectory, buildDirectoryFortvOS, logger);
			}
			else
			{
				CopyLaunchScreenResources(inEngineDir, appDirectory, buildDirectory, logger);
			}

			if (!createStubIPA)
			{
				CopyCloudResources(inProjectDirectory, appDirectory);

				// copy additional engine framework assets in
				// @todo tvos: TVOS probably needs its own assets?
				string frameworkAssetsPath = inEngineDir + "/Intermediate/IOS/FrameworkAssets";

				// Let project override assets if they exist
				if (Directory.Exists(inProjectDirectory + "/Intermediate/IOS/FrameworkAssets"))
				{
					frameworkAssetsPath = inProjectDirectory + "/Intermediate/IOS/FrameworkAssets";
				}

				if (Directory.Exists(frameworkAssetsPath))
				{
					CopyFolder(frameworkAssetsPath, appDirectory, true);
				}

				Directory.CreateDirectory(cookedContentDirectory);
			}

			return true;
		}

		public static bool GenerateTVOSPList(string projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName,
			string inEngineDir, string appDirectory, string? bundleID)
		{
			// @todo tvos: THIS!

			// generate the Info.plist for future use
			string buildDirectory = projectDirectory + "/Build/TVOS";
			bool skipDefaultPNGs = false;
			string intermediateDirectory = (isUnrealGame ? inEngineDir : projectDirectory) + "/Intermediate/TVOS";
			string plistFile = intermediateDirectory + "/" + gameName + "-Info.plist";
			// @todo tvos: This is really nasty - both IOS and TVOS are setting static vars
			UEDeployIOS.VersionUtilities.BuildDirectory = buildDirectory;
			UEDeployIOS.VersionUtilities.GameName = gameName;

			// read the old file
			string oldPListData = File.Exists(plistFile) ? File.ReadAllText(plistFile) : "";

			// get the settings from the ini file
			// plist replacements
			// @todo tvos: Are we going to make TVOS specific .ini files?
			DirectoryReference? dirRef = isUnrealGame
				? (!String.IsNullOrEmpty(UnrealBuildTool.GetRemoteIniPath()) ? new DirectoryReference(UnrealBuildTool.GetRemoteIniPath()!) : null)
				: new DirectoryReference(projectDirectory);
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, dirRef, UnrealTargetPlatform.IOS);

			// bundle display name
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleDisplayName", out string bundleDisplayName);

			// bundle identifier
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleIdentifier", out string bundleIdentifier);
			if (!String.IsNullOrEmpty(bundleID))
			{
				bundleIdentifier = bundleID;
			}

			// bundle name
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleName", out string bundleName);

			// short version string
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "VersionInfo", out string bundleShortVersion);

			// required capabilities
			string requiredCaps = "\t\t<string>arm64</string>\n";

			// generate the plist file
			StringBuilder text = new();
			text.AppendLine("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
			text.AppendLine("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">");
			text.AppendLine("<plist version=\"1.0\">");
			text.AppendLine("<dict>");
			text.AppendLine("\t<key>CFBundleDevelopmentRegion</key>");
			text.AppendLine("\t<string>en</string>");
			text.AppendLine("\t<key>CFBundleDisplayName</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", UEDeployIOS.EncodeBundleName(bundleDisplayName, projectName)));
			text.AppendLine("\t<key>CFBundleExecutable</key>");
			string bundleExecutable = isUnrealGame ? (isClient ? "UnrealClient" : "UnrealGame") : (isClient ? gameName + "Client" : gameName);
			text.AppendLine(String.Format("\t<string>{0}</string>", bundleExecutable));
			text.AppendLine("\t<key>CFBundleIdentifier</key>");
			string sanitizedBundleIdentifier = bundleIdentifier
				.Replace("[PROJECT_NAME]", projectName, StringComparison.Ordinal)
				.Replace("_", "", StringComparison.Ordinal);
			text.AppendLine(String.Format("\t<string>{0}</string>", sanitizedBundleIdentifier));
			text.AppendLine("\t<key>CFBundleInfoDictionaryVersion</key>");
			text.AppendLine("\t<string>6.0</string>");
			text.AppendLine("\t<key>CFBundleName</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", UEDeployIOS.EncodeBundleName(bundleName, projectName)));
			text.AppendLine("\t<key>CFBundlePackageType</key>");
			text.AppendLine("\t<string>APPL</string>");
			text.AppendLine("\t<key>CFBundleSignature</key>");
			text.AppendLine("\t<string>????</string>");
			text.AppendLine("\t<key>CFBundleVersion</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", UEDeployIOS.VersionUtilities.UpdateBundleVersion(oldPListData)));
			text.AppendLine("\t<key>CFBundleShortVersionString</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", bundleShortVersion));
			text.AppendLine("\t<key>LSRequiresIPhoneOS</key>");
			text.AppendLine("\t<true/>");
			text.AppendLine("\t<key>UIRequiredDeviceCapabilities</key>");
			text.AppendLine("\t<array>");
			foreach (string line in requiredCaps.Split("\r\n".ToCharArray()))
			{
				if (!String.IsNullOrWhiteSpace(line))
				{
					text.AppendLine(line);
				}
			}

			text.AppendLine("\t</array>");

			text.AppendLine("\t<key>TVTopShelfImage</key>");
			text.AppendLine("\t<dict>");
			text.AppendLine("\t\t<key>TVTopShelfPrimaryImageWide</key>");
			text.AppendLine("\t\t<string>Top Shelf Image Wide</string>");
			text.AppendLine("\t</dict>");
			text.AppendLine("\t<key>CFBundleIcons</key>");
			text.AppendLine("\t<dict>");
			text.AppendLine("\t\t<key>CFBundlePrimaryIcon</key>");
			text.AppendLine("\t\t<string>App Icon</string>");
			text.AppendLine("\t</dict>");
			text.AppendLine("\t<key>UILaunchStoryboardName</key>");
			text.AppendLine("\t<string>LaunchScreen</string>");

			// write the iCloud container identifier, if present in the old file
			if (!String.IsNullOrEmpty(oldPListData))
			{
				int index = oldPListData.IndexOf("ICloudContainerIdentifier", StringComparison.Ordinal);
				if (index > 0)
				{
					index = oldPListData.IndexOf("<string>", index, StringComparison.Ordinal) + 8;
					int length = oldPListData.IndexOf("</string>", index, StringComparison.Ordinal) - index;
					string iCloudContainerIdentifier = oldPListData.Substring(index, length);
					text.AppendLine("\t<key>ICloudContainerIdentifier</key>");
					text.AppendLine(String.Format("\t<string>{0}</string>", iCloudContainerIdentifier));
				}
			}

			text.AppendLine("</dict>");
			text.AppendLine("</plist>");

			// Create the intermediate directory if needed
			if (!Directory.Exists(intermediateDirectory))
			{
				Directory.CreateDirectory(intermediateDirectory);
			}

			File.WriteAllText(plistFile, text.ToString());

			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				if (!Directory.Exists(appDirectory))
				{
					Directory.CreateDirectory(appDirectory);
				}

				File.WriteAllText(appDirectory + "/Info.plist", text.ToString());
			}

			return skipDefaultPNGs;
		}
	}
}
