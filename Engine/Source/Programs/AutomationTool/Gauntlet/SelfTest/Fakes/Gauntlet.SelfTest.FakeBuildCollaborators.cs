// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using UnrealBuildTool;

namespace Gauntlet.SelfTest
{
	internal class FakeBuildReferenceResolver : IBuildReferenceResolver
	{
		private readonly string BuildName;
		private readonly IEnumerable<string> BuildPaths;

		public List<string> Requests { get; } = new List<string>();

		public FakeBuildReferenceResolver(string InBuildName, params string[] InBuildPaths)
		{
			BuildName = InBuildName;
			BuildPaths = InBuildPaths;
		}

		public bool ResolveBuildReference(
			string InBuildReference, Func<string, string> ResolutionDelegate, out IEnumerable<string> OutBuildPaths, out string OutBuildName)
		{
			Requests.Add(InBuildReference);
			OutBuildName = BuildName;
			OutBuildPaths = BuildName == null ? null : BuildPaths;
			return BuildName != null;
		}
	}

	internal class FakeBuildDiscoverer : IBuildDiscoverer
	{
		private readonly List<IBuild> Builds;

		public List<UnrealTargetPlatform> Requests { get; } = new List<UnrealTargetPlatform>();

		public FakeBuildDiscoverer(params IBuild[] InBuilds)
		{
			Builds = InBuilds.ToList();
		}

		public IEnumerable<IBuild> DiscoverBuilds(UnrealTargetPlatform InPlatform, UnrealTargetConfiguration InConfiguration)
		{
			Requests.Add(InPlatform);
			return Builds.Where(B => B.Platform == InPlatform).ToList();
		}
	}

	internal static class FakeBuildSource
	{
		private const string FakeBuildName = "FakeBuild";

		public static UnrealBuildSource Create(string InProjectName, FileReference InProjectPath, DirectoryReference InUnrealPath, params IBuild[] InBuilds)
		{
			return new UnrealBuildSource(InProjectName, InProjectPath, InUnrealPath, false, FakeBuildName,
				new FakeBuildReferenceResolver(FakeBuildName), new FakeBuildDiscoverer(InBuilds));
		}
	}
}
