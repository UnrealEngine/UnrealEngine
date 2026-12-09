// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class ConcertSyncCore : ModuleRules
	{
		public ConcertSyncCore(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Concert",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ConcertTransport",
					"Json",
					"TraceLog"
				}
			);

			// Have SQLiteCore inclusion gate match the uplugin definition
			bool bWithConcertHistory = Target.Type != TargetType.Client && Target.Type != TargetType.Server;
			PublicDefinitions.Add("WITH_CONCERT_HISTORY=" + (bWithConcertHistory ? "1" : "0"));
			if (bWithConcertHistory)
			{
				PrivateDependencyModuleNames.Add("SQLiteCore");
			}

			if (Target.bCompileAgainstEngine)
			{
				PublicDependencyModuleNames.AddRange(
					new string[]
					{
						"Engine",
					}
				);
			}
		}
	}
}
