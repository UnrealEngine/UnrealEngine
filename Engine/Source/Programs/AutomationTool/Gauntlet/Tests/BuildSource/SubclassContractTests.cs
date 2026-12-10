// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using AutomationTool;
using EpicGames.Core;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.BuildSource
{
	[TestClass]
	[DoNotParallelize]
	public sealed class SubclassContractTests
	{
		private sealed class FortniteShapedBuildSource : UnrealBuildSource
		{
			public List<string> Calls = new();
			public string? DelegateResult;

			public FortniteShapedBuildSource(string Reference)
				: base(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile, BuildTestEnvironment.UnrealPath, false, Reference,
					new[] { Path.GetTempPath() })
			{
			}

			protected override bool ResolveBuildReference(string InBuildReference, Func<string, string> ResolutionDelegate,
				out IEnumerable<string> OutBuildPaths, out string OutBuildName)
			{
				Calls.Add("Resolve");
				if (InBuildReference == "CUSTOM")
				{
					DelegateResult = ResolutionDelegate("");
					OutBuildName = "Custom";
					OutBuildPaths = Array.Empty<string>();
					return true;
				}
				return base.ResolveBuildReference(InBuildReference, ResolutionDelegate, out OutBuildPaths, out OutBuildName);
			}

			protected override void DiscoverBuilds(UnrealTargetPlatform InPlatform,
				UnrealTargetConfiguration InConfiguration = UnrealTargetConfiguration.Development)
			{
				if (HaveDiscoveredBuilds(InPlatform))
				{
					return;
				}
				Calls.Add("Discover");
				base.DiscoverBuilds(InPlatform, InConfiguration);
				AddBuild(new FakeBuild(InPlatform, UnrealTargetConfiguration.Development, UnrealTargetRole.Client));
			}

			protected override IBuild CreateEditorBuild(DirectoryReference InUnrealPath,
				UnrealTargetConfiguration InConfiguration = UnrealTargetConfiguration.Development)
			{
				Calls.Add("CreateEditor");
				return new FakeBuild(BuildHostPlatform.Current.Platform, InConfiguration, UnrealTargetRole.Editor);
			}

			protected override IBuild ShouldMakeBuildAvailable(IBuild InBuild)
			{
				Calls.Add("ShouldMake");
				return InBuild;
			}
		}

		[TestMethod]
		public void Construct_CustomReference_OverrideResolves()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FortniteShapedBuildSource Source = new FortniteShapedBuildSource("CUSTOM");

			Assert.AreEqual("Custom", Source.BuildName);
			CollectionAssert.AreEqual(new[] { "Resolve" }, Source.Calls);
			Assert.IsNotNull(Source.DelegateResult);
		}

		[TestMethod]
		public void Construct_PathReference_FallsThroughToBase()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			DirectoryInfo Dir = Directory.CreateTempSubdirectory("GauntletSub");
			try
			{
				FortniteShapedBuildSource Source = new FortniteShapedBuildSource(Dir.FullName);

				Assert.AreEqual(Dir.Name, Source.BuildName);
				Assert.AreEqual(1, Source.BuildPaths.Count());
			}
			finally
			{
				Dir.Delete(true);
			}
		}

		[TestMethod]
		public void GetBuildCount_HostPlatform_OverridesRunInOrder()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FortniteShapedBuildSource Source = new FortniteShapedBuildSource("CUSTOM");
			Assert.AreEqual(2, Source.GetBuildCount(BuildTestEnvironment.Host));
			CollectionAssert.AreEqual(new[] { "Resolve", "Discover", "CreateEditor", "ShouldMake", "ShouldMake" }, Source.Calls);

			int CallsAfterFirst = Source.Calls.Count;
			Assert.AreEqual(2, Source.GetBuildCount(BuildTestEnvironment.Host));
			Assert.AreEqual(CallsAfterFirst, Source.Calls.Count);
		}

		[TestMethod]
		public void GetBuildCount_OtherPlatform_SkipsEditorBuild()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FortniteShapedBuildSource Source = new FortniteShapedBuildSource("CUSTOM");

			Assert.AreEqual(1, Source.GetBuildCount(BuildTestEnvironment.OtherPlatform()));
			CollectionAssert.DoesNotContain(Source.Calls, "CreateEditor");
		}

		[TestMethod]
		public void Construct_UnknownReference_ThrowsAutomationException()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			AutomationException Ex = Assert.ThrowsExactly<AutomationException>(
				() => new UnrealBuildSource(BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile,
					BuildTestEnvironment.UnrealPath, false, "no-such-build-ref"));

			Assert.AreEqual(BuildTestEnvironment.UnresolvedMessage("no-such-build-ref"), Ex.Message);
		}
	}
}
