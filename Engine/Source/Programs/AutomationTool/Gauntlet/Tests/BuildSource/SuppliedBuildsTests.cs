// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.BuildSource
{
	[TestClass]
	[DoNotParallelize]
	public sealed class SuppliedBuildsTests
	{
		private static IBuild[] AllBuilds()
		{
			return new IBuild[]
			{
				BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client),
				BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Server),
				BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Linux, UnrealTargetRole.Server),
				BuildTestEnvironment.MakeBuild(BuildTestEnvironment.Host, UnrealTargetRole.Editor),
			};
		}

		private static int Expected(IBuild[] Builds, UnrealTargetPlatform Platform)
		{
			return Builds.Count(B => B.Platform == Platform);
		}

		[TestMethod]
		public void GetBuildCount_SuppliedBuilds_CountsPerPlatform()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			IBuild[] Builds = AllBuilds();
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(Builds);

			Assert.AreEqual(Expected(Builds, UnrealTargetPlatform.Win64), Source.GetBuildCount(UnrealTargetPlatform.Win64));
			Assert.AreEqual(Expected(Builds, UnrealTargetPlatform.Linux), Source.GetBuildCount(UnrealTargetPlatform.Linux));
		}

		[TestMethod]
		public void DiscoverBuilds_AsksDiscovererOncePerPlatform()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FakeBuildDiscoverer Discoverer = new FakeBuildDiscoverer(AllBuilds());
			UnrealBuildSource Source = new UnrealBuildSource(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile,
				BuildTestEnvironment.UnrealPath, false, "FakeBuild", new FakeBuildReferenceResolver("FakeBuild"), Discoverer);

			Source.GetBuildCount(UnrealTargetPlatform.Linux);
			Source.GetBuildCount(UnrealTargetPlatform.Linux);

			CollectionAssert.AreEqual(new[] { UnrealTargetPlatform.Linux }, Discoverer.Requests);
		}

		[TestMethod]
		public void CreateConfiguration_ClientServerEditor_UsesSuppliedBuilds()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			IBuild[] Builds = AllBuilds();
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(Builds);

			(UnrealTargetRole Role, UnrealTargetPlatform Platform, IBuild Build)[] Cases =
			{
				(UnrealTargetRole.Client, UnrealTargetPlatform.Win64, Builds[0]),
				(UnrealTargetRole.Server, UnrealTargetPlatform.Win64, Builds[1]),
				(UnrealTargetRole.Editor, BuildTestEnvironment.Host, Builds[3]),
			};

			foreach (var Case in Cases)
			{
				UnrealAppConfig Config = Source.CreateConfiguration(new UnrealSessionRole(Case.Role, Case.Platform, UnrealTargetConfiguration.Development));

				Assert.AreSame(Case.Build, Config.Build);
				Assert.AreEqual(Case.Role, Config.ProcessType);
				Assert.AreEqual(Case.Platform, Config.Platform);
				Assert.AreEqual(BuildTestEnvironment.ProjectName, Config.ProjectName);

				if (Case.Role == UnrealTargetRole.Editor)
				{
					StringAssert.Contains(Config.CommandLine, "GameFixture.uproject");
				}
			}
		}

		[TestMethod]
		public void Construct_NullDiscoverer_UsesDefault()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			UnrealBuildSource Source = new UnrealBuildSource(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile,
				null, false, "FakeBuild", new FakeBuildReferenceResolver("FakeBuild"), null);

			Assert.AreEqual(0, Source.GetBuildCount(BuildTestEnvironment.OtherPlatform()));
		}
	}
}
