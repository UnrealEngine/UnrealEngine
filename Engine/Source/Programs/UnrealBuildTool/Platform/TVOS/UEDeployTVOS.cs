// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class UEDeployTVOS : UEDeployIOS
	{
		public UEDeployTVOS(ILogger inLogger)
			: base(inLogger)
		{
		}

		protected override string GetTargetPlatformName()
		{
			return "TVOS";
		}

		public override bool GeneratePList(FileReference? projectFile, UnrealTargetConfiguration config, string projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, string inEngineDir, string appDirectory, List<string> uplScripts, string? bundleID, bool buildAsFramework)
		{
			if (AppleExports.CreatingAppOnWindows(projectFile))
			{
				return AppleOnWindowsAppMaker.GenerateTVOSPList(projectDirectory, isUnrealGame, gameName, isClient, projectName, inEngineDir, appDirectory, bundleID);
			}

			return base.GeneratePList(projectFile, config, projectDirectory, isUnrealGame, gameName, isClient, projectName, inEngineDir, appDirectory, uplScripts, bundleID, buildAsFramework);		
		}
	}
}
