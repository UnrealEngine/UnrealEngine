// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

namespace Gauntlet.SelfTest
{
	internal class FakeBuild : IBuild
	{
		public int PreferenceOrder { get; set; }

		public BuildFlags Flags { get; set; }

		public UnrealTargetPlatform Platform { get; set; }

		public string Flavor { get; set; } = "";

		public UnrealTargetConfiguration Configuration { get; set; }

		public bool SupportsAdditionalFileCopy { get; set; }

		public UnrealTargetRole Role { get; set; }

		public FakeBuild(UnrealTargetPlatform InPlatform, UnrealTargetConfiguration InConfiguration, UnrealTargetRole InRole)
		{
			Platform = InPlatform;
			Configuration = InConfiguration;
			Role = InRole;
			Flags = BuildFlags.CanReplaceCommandLine | BuildFlags.CanReplaceExecutable | BuildFlags.Loose;
		}

		public bool CanSupportRole(UnrealTargetRole InRoleType)
		{
			if (Role == UnrealTargetRole.Editor)
			{
				return InRoleType.UsesEditor();
			}
			if (InRoleType.IsEditor())
			{
				return Role.IsCookedEditor();
			}
			return InRoleType == Role;
		}

		public override string ToString()
		{
			return $"FakeBuild {Platform} {Configuration} {Role}";
		}
	}
}
