// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.BuildSource
{
	[TestClass]
	[DoNotParallelize]
	public sealed class BuildMatchingTests
	{
		private static UnrealSessionRole ClientRole(BuildFlags Flags = BuildFlags.None, string Flavor = "")
		{
			UnrealSessionRole Role = new UnrealSessionRole(UnrealTargetRole.Client, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development);
			Role.RequiredBuildFlags = Flags;
			Role.RequiredFlavor = Flavor;
			return Role;
		}

		[TestMethod]
		public void CanSupportRole_NoMatchingConfiguration_ReturnsFalseWithReason()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client, UnrealTargetConfiguration.Test));
			List<string> Reasons = new List<string>();

			Assert.IsFalse(Source.CanSupportRole(ClientRole(), ref Reasons));
			Assert.AreEqual(1, Reasons.Count);
			StringAssert.StartsWith(Reasons[0], "No build at");
		}

		[TestMethod]
		public void CanSupportRole_EditorRoleWithoutUnrealPath_ReturnsFalse()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			UnrealBuildSource Source = FakeBuildSource.Create(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile, null,
				new FakeBuild(BuildTestEnvironment.Host, UnrealTargetConfiguration.Development, UnrealTargetRole.Editor));
			UnrealSessionRole Role = new UnrealSessionRole(UnrealTargetRole.Editor, BuildTestEnvironment.Host, UnrealTargetConfiguration.Development);
			List<string> Reasons = new List<string>();

			Assert.IsFalse(Source.CanSupportRole(Role, ref Reasons));
			StringAssert.Contains(Reasons[0], "wants editor but no path to Unreal exists");
		}

		[TestMethod]
		public void CanSupportRole_NullRole_ReturnsTrue()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource();
			UnrealSessionRole Role = ClientRole();
			Role.RoleModifier = ERoleModifier.Null;
			List<string> Reasons = new List<string>();

			Assert.IsTrue(Source.CanSupportRole(Role, ref Reasons));
			Assert.AreEqual(0, Reasons.Count);
		}

		[TestMethod]
		public void CreateConfiguration_TwoMatches_PrefersLowestPreferenceOrder()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FakeBuild High = BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client);
			High.PreferenceOrder = 1;
			FakeBuild Low = BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client);
			Low.PreferenceOrder = 0;
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(High, Low);

			Assert.AreSame(Low, Source.CreateConfiguration(ClientRole()).Build);
		}

		[TestMethod]
		public void CreateConfiguration_RequiredFlavor_SelectsMatchingFlavor()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FakeBuild Plain = BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client);
			FakeBuild Asan = BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client);
			Asan.Flavor = "asan";
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(Plain, Asan);

			Assert.AreSame(Asan, Source.CreateConfiguration(ClientRole(Flavor: "asan")).Build);
		}

		[TestMethod]
		public void CreateConfiguration_RequiredFlags_SkipsBuildWithoutThem()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FakeBuild A = BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client);
			A.Flags = BuildFlags.CanReplaceCommandLine;
			FakeBuild B = BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client);
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(A, B);

			Assert.AreSame(B, Source.CreateConfiguration(ClientRole(BuildFlags.CanReplaceExecutable)).Build);
		}

		[TestMethod]
		public void CreateConfiguration_CanReplaceExecutable_FallsBackToOtherConfiguration()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FakeBuild TestBuild = BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Client, UnrealTargetConfiguration.Test);
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(TestBuild);

			Assert.AreSame(TestBuild, Source.CreateConfiguration(ClientRole(BuildFlags.CanReplaceExecutable)).Build);
		}

		[TestMethod]
		public void CreateConfiguration_UnsupportedRole_ReturnsNull()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			UnrealBuildSource Source = BuildTestEnvironment.CreateSource(
				BuildTestEnvironment.MakeBuild(UnrealTargetPlatform.Win64, UnrealTargetRole.Server));

			Assert.IsNull(Source.CreateConfiguration(ClientRole()));
		}
	}
}
