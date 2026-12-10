// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class TVOSProjectSettings : IOSProjectSettings
	{
		/// <summary>
		/// which devices the game is allowed to run on
		/// </summary>
		public override string RuntimeDevices => "3";

		public TVOSProjectSettings(FileReference? projectFile, string? bundle)
			: base(projectFile, UnrealTargetPlatform.TVOS, bundle)
		{
		}
	}

	class TVOSProvisioningData : IOSProvisioningData
	{
		public TVOSProvisioningData(TVOSProjectSettings projectSettings, bool forDistribution, ILogger logger)
			: base(projectSettings, true, forDistribution, logger)
		{
		}
	}

	class TVOSPlatform : IOSPlatform
	{
		public TVOSPlatform(UEBuildPlatformSDK inSDK, ILogger logger)
			: base(inSDK, UnrealTargetPlatform.TVOS, logger)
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

		public new TVOSProjectSettings ReadProjectSettings(FileReference? projectFile, string bundle = "")
		{
			return (TVOSProjectSettings)base.ReadProjectSettings(projectFile, bundle);
		}

		protected override IOSProjectSettings CreateProjectSettings(FileReference? projectFile, string? bundle)
		{
			return new TVOSProjectSettings(projectFile, bundle);
		}

		public TVOSProvisioningData ReadProvisioningData(TVOSProjectSettings projectSettings, bool forDistribution = false)
		{
			return (TVOSProvisioningData)base.ReadProvisioningData(projectSettings, forDistribution);
		}

		protected override IOSProvisioningData CreateProvisioningData(IOSProjectSettings projectSettings, bool forDistribution)
		{
			return new TVOSProvisioningData((TVOSProjectSettings)projectSettings, forDistribution, Logger);
		}

		public override void ModifyModuleRulesForOtherPlatform(string moduleName, ModuleRules rules, ReadOnlyTargetRules target)
		{
			base.ModifyModuleRulesForOtherPlatform(moduleName, rules, target);

			// don't do any target platform stuff if SDK is not available
			if (!UEBuildPlatform.IsPlatformAvailableForTarget(Platform, target))
			{
				return;
			}

			if ((target.Platform == UnrealTargetPlatform.Win64) || (target.Platform == UnrealTargetPlatform.Mac))
			{
				// allow standalone tools to use targetplatform modules, without needing Engine
				if (target.bForceBuildTargetPlatforms)
				{
					// @todo tvos: Make the module
					// InModule.AddPlatformSpecificDynamicallyLoadedModule("TVOSTargetPlatform");
				}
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
			compileEnvironment.Definitions.Add("PLATFORM_TVOS=1");
			compileEnvironment.Definitions.Add("UE_PLATFORM_TVOS=1");

			// TVOS uses only IOS header files, so use it's platform headers
			compileEnvironment.Definitions.Add("OVERRIDE_PLATFORM_HEADER_NAME=IOS");

		}

		/// <summary>
		/// Creates a toolchain instance for the given platform.
		/// </summary>
		/// <param name="target">The target being built</param>
		/// <returns>New toolchain instance.</returns>
		public override UEToolChain CreateToolChain(ReadOnlyTargetRules target)
		{
			TVOSProjectSettings projectSettings = ((TVOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.TVOS)).ReadProjectSettings(target.ProjectFile);
			return new TVOSToolChain(target, projectSettings, Logger);
		}

		public override void Deploy(TargetReceipt receipt)
		{
			new UEDeployTVOS(Logger).PrepTargetForDeployment(receipt);
		}
	}

	class TVOSPlatformFactory : UEBuildPlatformFactory
	{
		public override UnrealTargetPlatform TargetPlatform => UnrealTargetPlatform.TVOS;

		/// <summary>
		/// Register the platform with the UEBuildPlatform class
		/// </summary>
		public override void RegisterBuildPlatforms(ILogger logger)
		{
			ApplePlatformSDK sdk = new(logger);

			// Register this build platform for IOS
			UEBuildPlatform.RegisterBuildPlatform(new TVOSPlatform(sdk, logger), logger);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.TVOS, UnrealPlatformGroup.Apple);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.TVOS, UnrealPlatformGroup.IOS);
		}
	}
}

