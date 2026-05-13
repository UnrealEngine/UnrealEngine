// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class USDPregenInterchange : ModuleRules
	{
		public USDPregenInterchange(ReadOnlyTargetRules Target) : base(Target)
		{
			bUseRTTI = false;
			bLegalToDistributeObjectCode = true;
			bUseUnity = false;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"DeveloperSettings",
					"InterchangeCore",
					"USDPregenWrapper"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"InterchangeEngine",
					"InterchangeFactoryNodes",
					"InterchangeOpenUSDImport",
					"UnrealUSDWrapper",
					"UnrealEd",
					"AssetRegistry",
					"ContentBrowser",
					"AssetTools",
				}
			);
		}
	}
}
