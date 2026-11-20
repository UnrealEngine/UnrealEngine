// Copyright Epic Games, Inc. All Rights Reserved.

using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.BuildSource
{
	[TestClass]
	public sealed class FakeBuildTests
	{
		[TestMethod]
		public void CanSupportRole_EditorBuild_SupportsEditorRolesOnly()
		{
			FakeBuild Build = new FakeBuild(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, UnrealTargetRole.Editor);

			Assert.IsTrue(Build.CanSupportRole(UnrealTargetRole.Editor));
			Assert.IsFalse(Build.CanSupportRole(UnrealTargetRole.Client));
			Assert.IsFalse(Build.CanSupportRole(UnrealTargetRole.Server));
		}

		[TestMethod]
		public void CanSupportRole_ClientBuild_SupportsClientOnly()
		{
			FakeBuild Build = new FakeBuild(UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, UnrealTargetRole.Client);

			Assert.IsTrue(Build.CanSupportRole(UnrealTargetRole.Client));
			Assert.IsFalse(Build.CanSupportRole(UnrealTargetRole.Server));
			Assert.IsFalse(Build.CanSupportRole(UnrealTargetRole.Editor));
		}
	}
}
