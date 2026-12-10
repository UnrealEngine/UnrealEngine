// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using AutomationTool;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests.BuildSource
{
	[TestClass]
	[DoNotParallelize]
	public sealed class ResolverSeamTests
	{
		private static UnrealBuildSource Create(IBuildReferenceResolver? Resolver, string Reference = "any-ref")
		{
			return new UnrealBuildSource(
				BuildTestEnvironment.ProjectName, BuildTestEnvironment.ProjectFile, null, false, Reference, Resolver, null);
		}

		[TestMethod]
		public void Construct_FakeResolver_SetsNameAndPaths()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			FakeBuildReferenceResolver Resolver = new FakeBuildReferenceResolver("FakeBuild");
			UnrealBuildSource Source = Create(Resolver);

			Assert.AreEqual("FakeBuild", Source.BuildName);
			Assert.AreEqual(0, Source.BuildPaths.Count());
			CollectionAssert.AreEqual(new[] { "any-ref" }, Resolver.Requests);
			Assert.AreEqual("", Source.Branch);
			Assert.AreEqual(0, Source.Changelist);
		}

		[TestMethod]
		public void Construct_FakeResolver_ParsesBranchChangelistPreflight()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			UnrealBuildSource Source = Create(new FakeBuildReferenceResolver("++Fake+Main-CL-4242-PF-77"));

			Assert.AreEqual("//Fake/Main", Source.Branch);
			Assert.AreEqual(4242, Source.Changelist);
			Assert.AreEqual(77, Source.Preflight);
		}

		[TestMethod]
		public void Construct_FakeResolverUnresolved_ThrowsSameException()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			AutomationException Ex = Assert.ThrowsExactly<AutomationException>(() => Create(new FakeBuildReferenceResolver(null!)));
			Assert.AreEqual(BuildTestEnvironment.UnresolvedMessage("any-ref"), Ex.Message);
		}

		private sealed class TrueWithNullNameResolver : IBuildReferenceResolver
		{
			public bool ResolveBuildReference(
				string InBuildReference, Func<string, string> ResolutionDelegate, out IEnumerable<string> OutBuildPaths, out string OutBuildName)
			{
				OutBuildPaths = Array.Empty<string>();
				OutBuildName = null!;
				return true;
			}
		}

		[TestMethod]
		public void Construct_ResolverReturnsTrueWithNullName_ThrowsSameException()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			AutomationException Ex = Assert.ThrowsExactly<AutomationException>(() => Create(new TrueWithNullNameResolver()));
			Assert.AreEqual(BuildTestEnvironment.UnresolvedMessage("any-ref"), Ex.Message);
		}

		[TestMethod]
		public void Construct_NullResolver_UsesDefault()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment();
			DirectoryInfo Dir = Directory.CreateTempSubdirectory("GauntletSeam");
			try
			{
				UnrealBuildSource Source = Create(null, Dir.FullName);
				Assert.AreEqual(Dir.Name, Source.BuildName);
			}
			finally
			{
				Dir.Delete(true);
			}
		}

		[TestMethod]
		public void Construct_CommandLine_OverridesParsedValues()
		{
			using BuildTestEnvironment Env = new BuildTestEnvironment("-branch=//Over/Ride", "-changelist=9", "-preflight=3");
			UnrealBuildSource Source = Create(new FakeBuildReferenceResolver("++Fake+Main-CL-4242-PF-77"));

			Assert.AreEqual("//Over/Ride", Source.Branch);
			Assert.AreEqual(9, Source.Changelist);
			Assert.AreEqual(3, Source.Preflight);
		}
	}
}
