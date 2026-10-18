// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class UEDeployMac : UEBuildDeploy
	{
		public UEDeployMac(ILogger inLogger)
			: base(inLogger)
		{
		}

		public override bool PrepTargetForDeployment(TargetReceipt Receipt)
		{
			Logger.LogInformation("Deploying now!");
			return base.PrepTargetForDeployment(Receipt);
		}

		public static bool GeneratePList(string projectDirectory, bool bIsUnrealGame, string gameName, string projectName, string inEngineDir, string exeName, TargetType targetType)
		{
			string intermediateDirectory = (bIsUnrealGame ? inEngineDir : projectDirectory) + "/Intermediate/Mac";
			string destPListFile = intermediateDirectory + "/" + exeName + "-Info.plist";
			string srcPListFile = (bIsUnrealGame ? (inEngineDir + "Source/Programs/") : (projectDirectory + "/Source/")) + gameName + "/Resources/Mac/Info.plist";
			if (!File.Exists(srcPListFile))
			{
				srcPListFile = inEngineDir + "/Source/Runtime/Launch/Resources/Mac/Info.plist";
			}

			string plistData;
			if (File.Exists(srcPListFile))
			{
				plistData = File.ReadAllText(srcPListFile);
			}
			else
			{
				return false;
			}

			// bundle identifier
			// plist replacements
			DirectoryReference? dirRef = bIsUnrealGame ? (!System.String.IsNullOrEmpty(UnrealBuildTool.GetRemoteIniPath()) ? new DirectoryReference(UnrealBuildTool.GetRemoteIniPath()!) : null) : new DirectoryReference(projectDirectory);
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, dirRef, UnrealTargetPlatform.IOS);

			string bundleIdentifier;
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleIdentifier", out bundleIdentifier);

			string bundleVersion = MacToolChain.LoadEngineDisplayVersion();
			// duplicating some logic in MacToolchain for the BundleID
			string[] exeNameParts = exeName.Split('-');
			bool bBuildingEditor = exeNameParts[0].EndsWith("Editor", StringComparison.Ordinal);
			string finalBundleID = bBuildingEditor ? $"com.epicgames.{exeNameParts[0]}" : bundleIdentifier.Replace("[PROJECT_NAME]", projectName, StringComparison.Ordinal);
			finalBundleID = finalBundleID.Replace("_", "", StringComparison.Ordinal);

			plistData = plistData.Replace("${EXECUTABLE_NAME}", exeName, StringComparison.Ordinal).
				Replace("${APP_NAME}", finalBundleID, StringComparison.Ordinal).
				Replace("${ICON_NAME}", gameName, StringComparison.Ordinal).
				Replace("${MACOSX_DEPLOYMENT_TARGET}", MacToolChainSettings.MinMacDeploymentVersion(targetType), StringComparison.Ordinal).
				Replace("${BUNDLE_VERSION}", bundleVersion, StringComparison.Ordinal);

			if (!Directory.Exists(intermediateDirectory))
			{
				Directory.CreateDirectory(intermediateDirectory);
			}
			File.WriteAllText(destPListFile, plistData);

			return true;
		}
	}
}
