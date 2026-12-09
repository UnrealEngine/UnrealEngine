// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Text;
using System.Xml.Linq;

namespace UnrealBuildTool
{
	class UEDeployVisionOS : UEDeployIOS
	{

		public UEDeployVisionOS(ILogger inLogger)
			: base(inLogger)
		{
		}

		protected override string GetTargetPlatformName()
		{
			return "VisionOS";
		}

		public static bool GenerateVisionOSPList(string projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, string inEngineDir, string appDirectory, UnrealPluginLanguage? upl, string? bundleID)
		{
			// @todo visionos: THIS!

			// generate the Info.plist for future use
			string buildDirectory = projectDirectory + "/Build/VisionOS";
			bool skipDefaultPNGs = false;
			string intermediateDirectory = (isUnrealGame ? inEngineDir : projectDirectory) + "/Intermediate/VisionOS";
			string plistFile = intermediateDirectory + "/" + gameName + "-Info.plist";
			// @todo tvos: This is really nasty - both IOS and TVOS are setting static vars
			VersionUtilities.BuildDirectory = buildDirectory;
			VersionUtilities.GameName = gameName;

			// read the old file
			string oldPListData = File.Exists(plistFile) ? File.ReadAllText(plistFile) : "";

			// get the settings from the ini file
			// plist replacements
			// @todo tvos: Are we going to make TVOS specific .ini files?
			DirectoryReference? dirRef = isUnrealGame ? (!String.IsNullOrEmpty(UnrealBuildTool.GetRemoteIniPath()) ? new DirectoryReference(UnrealBuildTool.GetRemoteIniPath()!) : null) : new DirectoryReference(projectDirectory);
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

			// @todo Handle visionOS minimum supported version properly.
			//Ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "MinimumiOSVersion", out string MinVersionSetting);
			//string MinVersion = GetMinimumOSVersion(MinVersionSetting, Logger);

			// @todo Handle visionOS additional plist data properly.
			//Ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "AdditionalPlistData", out string ExtraData);

			// generate the plist file
			StringBuilder text = new();
			text.AppendLine("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
			text.AppendLine("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">");
			text.AppendLine("<plist version=\"1.0\">");
			text.AppendLine("<dict>");
			text.AppendLine("\t<key>CFBundleDevelopmentRegion</key>");
			text.AppendLine("\t<string>en</string>");
			text.AppendLine("\t<key>CFBundleDisplayName</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", EncodeBundleName(bundleDisplayName, projectName)));
			text.AppendLine("\t<key>CFBundleExecutable</key>");
			string bundleExecutable = isUnrealGame ?
				(isClient ? "UnrealClient" : "UnrealGame") :
				(isClient ? gameName + "Client" : gameName);
			text.AppendLine(String.Format("\t<string>{0}</string>", bundleExecutable));
			text.AppendLine("\t<key>CFBundleIdentifier</key>");
			string sanitizedBundleIdentifier = bundleIdentifier
				.Replace("[PROJECT_NAME]", projectName, StringComparison.Ordinal)
				.Replace("_", "", StringComparison.Ordinal);
			text.AppendLine($"\t<string>{sanitizedBundleIdentifier}</string>");
			text.AppendLine("\t<key>CFBundleInfoDictionaryVersion</key>");
			text.AppendLine("\t<string>6.0</string>");
			text.AppendLine("\t<key>CFBundleName</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", EncodeBundleName(bundleName, projectName)));
			text.AppendLine("\t<key>CFBundlePackageType</key>");
			text.AppendLine("\t<string>APPL</string>");
			text.AppendLine("\t<key>CFBundleSignature</key>");
			text.AppendLine("\t<string>????</string>");
			text.AppendLine("\t<key>CFBundleVersion</key>");
			text.AppendLine(String.Format("\t<string>{0}</string>", VersionUtilities.UpdateBundleVersion(oldPListData)));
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
			}
			else
			{
				File.WriteAllText(plistFile, text.ToString());
			}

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

		public override bool GeneratePList(FileReference? projectFile, UnrealTargetConfiguration config, string projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, string inEngineDir, string appDirectory, List<string> uplScripts, string? bundleID, bool buildAsFramework)
		{
			return GenerateVisionOSPList(projectDirectory, isUnrealGame, gameName, isClient, projectName, inEngineDir, appDirectory, null, bundleID);
		}
	}
}
