// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.BuildSource
{
	[TestClass]
	public sealed class StagedBuildFixtureTests
	{
		const string BuildName = "++Fixture+Main-CL-4242-PF-77";

		[TestMethod]
		public void Create_WritesDesktopLayouts()
		{
			UnrealTargetPlatform[] Platforms = { UnrealTargetPlatform.Win64, UnrealTargetPlatform.Linux, UnrealTargetPlatform.Mac };
			UnrealTargetConfiguration[] Configs = { UnrealTargetConfiguration.Development, UnrealTargetConfiguration.Test };

			using StagedBuildFixture Fixture = new StagedBuildFixture(BuildName, BuildTestEnvironment.ProjectName, Platforms, Configs);

			Assert.AreEqual(Path.Combine(Fixture.OwnedPath, BuildName), Fixture.RootPath);
			Assert.AreEqual(BuildTestEnvironment.ProjectName, Fixture.ProjectName);

			foreach (string Role in new[] { "Client", "Server" })
			{
				string WinBin = Path.Combine(Fixture.RootPath, "Windows" + Role, BuildTestEnvironment.ProjectName, "Binaries", "Win64");
				Assert.IsTrue(Directory.Exists(Path.Combine(Fixture.RootPath, "Windows" + Role, BuildTestEnvironment.ProjectName, "Content")));
				Assert.IsTrue(File.Exists(Path.Combine(WinBin, "Fixture" + Role + ".exe")));
				Assert.IsTrue(File.Exists(Path.Combine(WinBin, "Fixture" + Role + "-Win64-Test.exe")));

				string LinuxBin = Path.Combine(Fixture.RootPath, "Linux" + Role, BuildTestEnvironment.ProjectName, "Binaries", "Linux");
				Assert.IsTrue(File.Exists(Path.Combine(LinuxBin, "Fixture" + Role)));
				Assert.IsTrue(File.Exists(Path.Combine(LinuxBin, "Fixture" + Role + "-Linux-Test")));

				string MacBin = Path.Combine(Fixture.RootPath, "Mac" + Role, BuildTestEnvironment.ProjectName, "Binaries", "Mac");
				Assert.IsTrue(Directory.Exists(Path.Combine(MacBin, "Fixture" + Role + ".app", "Contents", "MacOS")));
				Assert.IsTrue(Directory.Exists(Path.Combine(MacBin, "Fixture" + Role + "-Mac-Test.app", "Contents", "MacOS")));
			}

			Fixture.WriteArtifactMetadata("//Meta/Branch", "5151", "88", "MetaBuild");
			string Json = File.ReadAllText(Path.Combine(Fixture.RootPath, "artifactmetadata.json"));
			StringAssert.Contains(Json, "\"branch\"");
			StringAssert.Contains(Json, "//Meta/Branch");
			StringAssert.Contains(Json, "\"buildName\"");
		}

		[TestMethod]
		public void Dispose_RemovesEverythingItCreated()
		{
			StagedBuildFixture Fixture = new StagedBuildFixture(BuildName, BuildTestEnvironment.ProjectName,
				new[] { UnrealTargetPlatform.Win64 }, new[] { UnrealTargetConfiguration.Development });
			string Owned = Fixture.OwnedPath;
			Assert.IsTrue(Directory.Exists(Owned));

			Fixture.Dispose();

			Assert.IsFalse(Directory.Exists(Owned));
		}
	}
}
