// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests.TestUtilities
{
	[TestClass]
	public static class StaticTargetRulesInitializer
	{
		internal const string UBTTestFolderPrefix = "UBT-Test-";
		internal static readonly string UBTTestFolderRoot = Path.GetTempPath();

		[AssemblyInitialize]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "AssemblyInitialize requirement")]
		public static void InitializeBuildEnvironment(TestContext context)
		{
			// Clean any previous runs linger temp folder
			// Remarks: this is due to target rules modules dll being held by the test process; full cleanup not feasible on existing run
			string[] subfolders = Directory.GetDirectories(UBTTestFolderRoot, $"{UBTTestFolderPrefix}*", SearchOption.TopDirectoryOnly);

			foreach (string folder in subfolders)
			{
				if (Directory.Exists(folder))
				{
					try
					{
						Directory.Delete(folder, true);
					}
					catch (Exception) { }
				}
			}

            // Example, on how to register a fully stubbed test environment.
            /*
			 	UEBuildPlatform.RegisterBuildPlatform(
					new TestBuildPlatform(
							UnrealTargetPlatform.Win64,
							new TestSDK(logger),
							new UnrealArchitectureConfig(UnrealArch.X64),
							logger),
					logger
			);*/

            ILogger logger = new TestLogger();

			if (!UEBuildPlatform.TryGetBuildPlatform(UnrealTargetPlatform.Win64, out UEBuildPlatform? _))
			{
				MicrosoftPlatformSDK sdk = new MicrosoftPlatformSDK(logger);
				UEBuildPlatform.RegisterBuildPlatform(new WindowsPlatform(UnrealTargetPlatform.Win64, sdk, logger), logger);
			}

			if (!UEBuildPlatform.TryGetBuildPlatform(UnrealTargetPlatform.Android, out UEBuildPlatform? _))
			{
				AndroidPlatformSDK sdk = new AndroidPlatformSDK(logger);
				UEBuildPlatform.RegisterBuildPlatform(new AndroidPlatform(sdk, logger), logger);
			}

			XmlConfig.ReadConfigFiles(null, null, logger);
		}
	}
}
