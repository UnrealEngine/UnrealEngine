// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet.Tests.BuildSource;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UE;
using UnrealBuildTool;

namespace Gauntlet.Tests.Unreal.Automation
{
	/// <summary>
	/// The client command line BootTest builds, on the fake build source (no session, no device): every boot test quits its client once
	/// booted, except one whose ShouldQuitAfterBoot is false
	/// </summary>
	[TestClass]
	[DoNotParallelize]
	public sealed class BootTestConfigurationTests
	{
		private const string SoftQuit = "Automation SoftQuit";

		BuildTestEnvironment Environment = null!;

		[TestInitialize]
		public void Setup()
		{
			Environment = new BuildTestEnvironment();
		}

		[TestCleanup]
		public void Cleanup()
		{
			Environment.Dispose();
		}

		/// <summary>A Development client on this host, from the fake build source</summary>
		private static UnrealTestContext CreateClientContext()
		{
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(BuildTestEnvironment.MakeBuild(BuildTestEnvironment.Host, UnrealTargetRole.Client));
			Dictionary<UnrealTargetRole, UnrealTestRoleContext> Roles = new Dictionary<UnrealTargetRole, UnrealTestRoleContext>
			{
				[UnrealTargetRole.Client] = new UnrealTestRoleContext
				{
					Type = UnrealTargetRole.Client,
					Platform = BuildTestEnvironment.Host,
					Configuration = UnrealTargetConfiguration.Development,
				},
			};
			return new UnrealTestContext(Source, Roles, new UnrealTestOptions());
		}

		private static string GetClientCommandLine(UnrealTestConfiguration Config)
		{
			return Config.RequireRole(UnrealTargetRole.Client).CommandLineParams.GenerateFullCommandLine();
		}

		/// <summary>The node never starts; its Dispose and finalizer run session cleanup that needs a UAT environment. Called right after
		/// construction, so a failing assert does not leave the finalizer to crash the test host.</summary>
		private static void SkipCleanup(object Test)
		{
			GC.SuppressFinalize(Test);
		}

		[TestMethod]
		public void GetConfiguration_DefaultBootTest_AddsSoftQuit()
		{
			BootTest Test = new BootTest(CreateClientContext());
			SkipCleanup(Test);
			StringAssert.Contains(GetClientCommandLine(Test.GetConfiguration()), SoftQuit);
		}

		[TestMethod]
		public void GetConfiguration_PackagedSmokeTest_OmitsSoftQuit()
		{
			// Its client must run on to its own -seconds= exit
			PackagedSmokeTest Test = new PackagedSmokeTest(CreateClientContext());
			SkipCleanup(Test);
			string CommandLine = GetClientCommandLine(Test.GetConfiguration());
			Assert.IsFalse(CommandLine.Contains(SoftQuit), "Unexpected " + SoftQuit + " in: " + CommandLine);
			// The same command line carries the test's own timer, so this is the configuration the test launches with
			PackagedSmokeTestConfiguration Defaults = new PackagedSmokeTestConfiguration();
			StringAssert.Contains(CommandLine, "-seconds=" + PackagedSmokeTestRules.GetTimedExitSeconds(Defaults.BootBudgetSeconds, Defaults.AliveSeconds));
		}
	}
}
