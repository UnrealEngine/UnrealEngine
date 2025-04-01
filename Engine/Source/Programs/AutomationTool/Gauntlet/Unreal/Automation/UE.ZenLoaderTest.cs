// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using Gauntlet;
using UnrealBuildTool;

namespace UE
{
	public class ZenLoaderTest : UnrealTestNode<UnrealTestConfiguration>
	{
		public ZenLoaderTest(UnrealTestContext InContext) : base(InContext)
		{
			string ContentPath = Path.Combine(Context.Options.Build, GetTargetPlatformName(), Context.Options.Project, "Content");

			if (!Directory.Exists(ContentPath))
			{
				Directory.CreateDirectory(ContentPath); // TODO remove after the bug UE-254908 is fixed
			}
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();
			UnrealTestRole ClientRole = Config.RequireRole(UnrealTargetRole.Client);

			ClientRole.CommandLine += @" -log -ExecCmds=""Automation SoftQuit""";

			return Config;
		}

		private string GetTargetPlatformName()
		{
			UnrealTargetPlatform? TargetPlatform = Context.Constraint.Platform ?? UnrealTargetPlatform.Win64;
			string TargetPlatformName = TargetPlatform == UnrealTargetPlatform.Win64 ? "Windows" : TargetPlatform.ToString();

			return TargetPlatformName;
		}
	}
}
