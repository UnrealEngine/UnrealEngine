// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class VisionOSProjectSettings : IOSProjectSettings
	{
		// @todo get these from ini or whatever
		public override string RuntimeDevices => "7";
		public override string RuntimeVersion => UEBuildPlatformSDK.GetSDKForPlatform("VisionOS")!.GetSoftwareInfo()!.Min!;

		public VisionOSProjectSettings(FileReference? projectFile, string? bundle)
			: base(projectFile, UnrealTargetPlatform.VisionOS, bundle)
		{
		}
	}

	class VisionOSPlatform : IOSPlatform
	{
		// Cached VisionOS sdk version from the toolchain, which detects it.
		private float _sdkVersionFloat = 0.0f;

		public VisionOSPlatform(UEBuildPlatformSDK inSDK, ILogger logger)
			: base(inSDK, UnrealTargetPlatform.VisionOS, logger)
		{
		}

		public override void ValidateTarget(TargetRules target)
		{
			base.ValidateTarget(target);

			// make sure we add Metal, in case base class got it wrong
			if (target.GlobalDefinitions.Remove("HAS_METAL=0"))
			{
				target.GlobalDefinitions.Add("HAS_METAL=1");
				target.ExtraModuleNames.Add("MetalRHI");
			}
		}

		public new VisionOSProjectSettings ReadProjectSettings(FileReference? projectFile, string bundle = "")
		{
			return (VisionOSProjectSettings)base.ReadProjectSettings(projectFile, bundle);
		}

		protected override IOSProjectSettings CreateProjectSettings(FileReference? projectFile, string? bundle)
		{
			return new VisionOSProjectSettings(projectFile, bundle);
		}

		public override void ModifyModuleRulesForOtherPlatform(string moduleName, ModuleRules rules, ReadOnlyTargetRules target)
		{
			base.ModifyModuleRulesForOtherPlatform(moduleName, rules, target);

			bool isPlatformAvailableForTarget = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, target, ignoreSDKCheck: true);
			bool isPlatformAvailableForTargetWithSDK = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, target);
			// don't do any target platform stuff if SDK is not available
			if (!isPlatformAvailableForTarget)
			{
				return;
			}

			if (!target.bBuildRequiresCookedData)
			{
				if (target.Platform == UnrealTargetPlatform.Mac || target.Platform == UnrealTargetPlatform.Win64)
				{
					if ((moduleName == "Engine" && target.bBuildDeveloperTools) ||
						(moduleName == "TargetPlatform" && target.bForceBuildTargetPlatforms))
					{
						rules.DynamicallyLoadedModuleNames.Add("VisionOSTargetPlatformSettings");
						if (isPlatformAvailableForTargetWithSDK)
						{
							rules.DynamicallyLoadedModuleNames.Add("VisionOSTargetPlatform");
							rules.DynamicallyLoadedModuleNames.Add("VisionOSTargetPlatformControls");
						}
					}
				}
			}

			if (moduleName == "UnrealEd" && isPlatformAvailableForTargetWithSDK)
			{
				rules.DynamicallyLoadedModuleNames.Add("VisionOSPlatformEditor");
			}
		}

		/// <summary>
		/// Setup the target environment for building
		/// </summary>
		/// <param name="target">Settings for the target being compiled</param>
		/// <param name="compileEnvironment">The compile environment for this target</param>
		/// <param name="linkEnvironment">The link environment for this target</param>
		public override void SetUpEnvironment(ReadOnlyTargetRules target, CppCompileEnvironment compileEnvironment, LinkEnvironment linkEnvironment)
		{
			base.SetUpEnvironment(target, compileEnvironment, linkEnvironment);
			compileEnvironment.Definitions.Add("PLATFORM_VISIONOS=1");
			compileEnvironment.Definitions.Add("UE_PLATFORM_VISIONOS=1");

			if (_sdkVersionFloat < 2.0)
			{
				compileEnvironment.Definitions.Add("VISIONOS_MAJOR_VERSION=1");
			}
			else
			{
				compileEnvironment.Definitions.Add("VISIONOS_MAJOR_VERSION=2");
			}

			// VisionOS uses only IOS header files, so use it's platform headers
			compileEnvironment.Definitions.Add("OVERRIDE_PLATFORM_HEADER_NAME=IOS");
		}

		/// <summary>
		/// Creates a toolchain instance for the given platform.
		/// </summary>
		/// <param name="target">The target being built</param>
		/// <returns>New toolchain instance.</returns>
		public override UEToolChain CreateToolChain(ReadOnlyTargetRules target)
		{
			VisionOSProjectSettings projectSettings = ((VisionOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.VisionOS)).ReadProjectSettings(target.ProjectFile);
			VisionOSToolChain newToolChain = new(target, projectSettings, Logger);
			_sdkVersionFloat = newToolChain.SDKVersionFloat;
			return newToolChain;
		}

		public override void Deploy(TargetReceipt receipt)
		{
			new UEDeployVisionOS(Logger).PrepTargetForDeployment(receipt);
		}
	}

	class VisionOSPlatformFactory : UEBuildPlatformFactory
	{
		public override UnrealTargetPlatform TargetPlatform => UnrealTargetPlatform.VisionOS;

		/// <summary>
		/// Register the platform with the UEBuildPlatform class
		/// </summary>
		public override void RegisterBuildPlatforms(ILogger logger)
		{
			ApplePlatformSDK sdk = new(logger);

			// Register this build platform for IOS
			UEBuildPlatform.RegisterBuildPlatform(new VisionOSPlatform(sdk, logger), logger);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.VisionOS, UnrealPlatformGroup.Apple);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.VisionOS, UnrealPlatformGroup.IOS);
		}
	}
}

