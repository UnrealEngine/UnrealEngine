// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;

namespace UnrealBuildTool.Rules
{
	public class ChaosDeformableEngine : ModuleRules
	{
        public ChaosDeformableEngine(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupModulePhysicsSupport(Target);
			PublicIncludePaths.AddRange(
				new string[] {
					// ... add public include paths required here ...
				}
				);

			if (Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.Add("DerivedDataCache");
			}

			PrivateIncludePathModuleNames.AddRange(
				new string[]
				{
					"ChaosClothAsset",
					"DerivedDataCache",
				});

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"ChaosClothAssetEngine",
					"ChaosDeformableBaseEngine",
					"ChaosDeformable",
					"ChaosFleshEngine",
					"ClothingSystemRuntimeCommon",
					"ClothingSystemRuntimeInterface",
					"DataflowSimulation",
					"Engine",
					// ... add other public dependencies that you statically link with here ...
				}
				);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Chaos",
					"ChaosCaching",
					"ChaosCloth",
					"ChaosClothAsset",
					"ChaosOutfitAssetEngine",
					"DataflowCore",
					"DataflowEngine",
					"RenderCore",
					"RHI",
				}
				);

			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"ChaosCachingUSD",
						"UnrealUSDWrapper",
						"USDClasses",
						"USDUtilities",
					});
			}
			else
			{
				PrivateDefinitions.Add("USE_USD_SDK=0");
			}

			DynamicallyLoadedModuleNames.AddRange(
				new string[]
				{
					// ... add any modules that your module loads dynamically here ...
				}
				);

			PrivateDefinitions.Add("CHAOS_INCLUDE_LEVEL_1=1");

			bool bIsUsdSdkEnabled = UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);

			// Build flavor selection copied from UnrealUSDWrapper, then modified.
			// Currently only Win64 is supported.
			if (bIsUsdSdkEnabled && (Target.Type == TargetType.Editor && Target.Platform == UnrealTargetPlatform.Win64))
			{
				bUseRTTI = true;
				PublicDefinitions.Add("DO_USD_CACHING=1");
			}
			else
			{
				PublicDefinitions.Add("DO_USD_CACHING=0");
			}
		}
		
	}
}
