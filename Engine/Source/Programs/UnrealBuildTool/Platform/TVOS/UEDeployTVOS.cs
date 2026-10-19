// Copyright Epic Games, Inc. All Rights Reserved.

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

		public override bool GeneratePList(FileReference? ProjectFile, UnrealTargetConfiguration Config, string ProjectDirectory, bool isUnrealGame, string GameName, bool isClient, string ProjectName, string InEngineDir, string AppDirectory, List<string> UPLScripts, string? BundleID, bool buildAsFramework)
		{
			if (AppleExports.CreatingAppOnWindows(ProjectFile))
			{
				return AppleOnWindowsAppMaker.GenerateTVOSPList(ProjectDirectory, isUnrealGame, GameName, isClient, ProjectName, InEngineDir, AppDirectory, BundleID);
			}

			return base.GeneratePList(ProjectFile, Config, ProjectDirectory, isUnrealGame, GameName, isClient, ProjectName, InEngineDir, AppDirectory, UPLScripts, BundleID, buildAsFramework);		
		}
	}
}
