// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.IO;
using System.Linq;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.BuildSource
{
	[TestClass]
	[DoNotParallelize]
	public sealed class DefaultDiscoveryTests
	{
		const string BuildName = "++Fixture+Main-CL-4242-PF-77";

		private static readonly UnrealTargetPlatform[] Platforms = { UnrealTargetPlatform.Win64, UnrealTargetPlatform.Linux, UnrealTargetPlatform.Mac };
		private static readonly UnrealTargetConfiguration[] Configs = { UnrealTargetConfiguration.Development, UnrealTargetConfiguration.Test };

		[ClassInitialize]
		public static void ClassInit(TestContext Context)
		{
			BuildTestEnvironment.EnsureAutomationPlatforms();
		}

		private static StagedBuildFixture CreateFixture()
		{
			return new StagedBuildFixture(BuildName, BuildTestEnvironment.ProjectName, Platforms, Configs);
		}

		private static UnrealBuildSource CreateSource(StagedBuildFixture Fixture)
		{
			return new UnrealBuildSource(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile, null, false, Fixture.RootPath);
		}

		[DataTestMethod]
		[DataRow("Win64")]
		[DataRow("Linux")]
		[DataRow("Mac")]
		public void Discovery_FindsClientAndServer(string PlatformName)
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			using StagedBuildFixture Fixture = CreateFixture();
			UnrealBuildSource Source = CreateSource(Fixture);
			UnrealTargetPlatform Platform = UnrealTargetPlatform.Parse(PlatformName);

			Assert.AreEqual(4, Source.GetBuildCount(Platform));

			foreach (UnrealTargetConfiguration Config in Configs)
			{
				foreach (UnrealTargetRole Role in new[] { UnrealTargetRole.Client, UnrealTargetRole.Server })
				{
					List<string> Reasons = new List<string>();
					Assert.IsTrue(Source.CanSupportRole(new UnrealSessionRole(Role, Platform, Config), ref Reasons), string.Join(";", Reasons));
				}
			}

			UnrealSessionRole ClientRole = new UnrealSessionRole(UnrealTargetRole.Client, Platform, UnrealTargetConfiguration.Development);
			StagedBuild? Build = Source.CreateConfiguration(ClientRole).Build as StagedBuild;
			Assert.IsNotNull(Build);
			Assert.AreEqual(UnrealTargetRole.Client, Build.Role);
		}

		[TestMethod]
		public void Resolve_FullPath_ParsesBranchChangelistPreflightFromFolderName()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			using StagedBuildFixture Fixture = CreateFixture();
			UnrealBuildSource Source = CreateSource(Fixture);

			Assert.AreEqual(BuildName, Source.BuildName);
			Assert.AreEqual("//Fixture/Main", Source.Branch);
			Assert.AreEqual(4242, Source.Changelist);
			Assert.AreEqual(77, Source.Preflight);
			Assert.AreEqual(new DirectoryInfo(Fixture.RootPath).FullName, Source.BuildPaths.Single());
		}

		[TestMethod]
		public void Resolve_ArtifactMetadata_OverridesFolderName()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			using StagedBuildFixture Fixture = CreateFixture();
			Fixture.WriteArtifactMetadata("//Meta/Branch", "5151", "88", "MetaBuild");
			UnrealBuildSource Source = CreateSource(Fixture);

			Assert.AreEqual("//Meta/Branch", Source.Branch);
			Assert.AreEqual(5151, Source.Changelist);
			Assert.AreEqual(88, Source.Preflight);
			Assert.AreEqual("MetaBuild", Source.BuildName);
		}

		[TestMethod]
		public void Resolve_SearchPath_FindsNamedBuild()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			using StagedBuildFixture Fixture = CreateFixture();

			UnrealBuildSource Source = new UnrealBuildSource(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile, null, false,
				BuildName, new[] { Fixture.OwnedPath });

			Assert.AreEqual(new DirectoryInfo(Fixture.RootPath).FullName, Source.BuildPaths.Single());
		}

		// BuildGraph writes the file at the artifact root, which is passed as a full -build= path; a named build has none there.
		[TestMethod]
		public void Resolve_SearchPathNamedBuild_IgnoresArtifactMetadata()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			using StagedBuildFixture Fixture = CreateFixture();
			Fixture.WriteArtifactMetadata("//Meta/Branch", "5151", "88", "MetaBuild");

			UnrealBuildSource Source = new UnrealBuildSource(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile, null, false,
				BuildName, new[] { Fixture.OwnedPath });

			Assert.AreEqual("//Fixture/Main", Source.Branch);
			Assert.AreEqual(4242, Source.Changelist);
			Assert.AreEqual(77, Source.Preflight);
			Assert.AreEqual(BuildName, Source.BuildName);
		}

		[TestMethod]
		public void Resolve_CommandLine_OverridesMetadata()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment("-branch=//Over/Ride", "-changelist=9", "-preflight=3");
			using StagedBuildFixture Fixture = CreateFixture();
			Fixture.WriteArtifactMetadata("//Meta/Branch", "5151", "88", "MetaBuild");
			UnrealBuildSource Source = CreateSource(Fixture);

			Assert.AreEqual("//Over/Ride", Source.Branch);
			Assert.AreEqual(9, Source.Changelist);
			Assert.AreEqual(3, Source.Preflight);
		}
	}
}
