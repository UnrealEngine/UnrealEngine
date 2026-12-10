// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// Turns a build reference into a build name and paths. A false return or a null or empty name means the reference is unresolved.
	/// </summary>
	public interface IBuildReferenceResolver
	{
		bool ResolveBuildReference(
			string InBuildReference, Func<string, string> ResolutionDelegate, out IEnumerable<string> OutBuildPaths, out string OutBuildName);
	}

	/// <summary>
	/// Finds every build, editor build included, for a platform and configuration.
	/// </summary>
	public interface IBuildDiscoverer
	{
		IEnumerable<IBuild> DiscoverBuilds(UnrealTargetPlatform InPlatform, UnrealTargetConfiguration InConfiguration);
	}

	internal sealed class DefaultBuildReferenceResolver : IBuildReferenceResolver
	{
		private readonly UnrealBuildSource Source;

		public DefaultBuildReferenceResolver(UnrealBuildSource InSource)
		{
			Source = InSource;
		}

		public bool ResolveBuildReference(
			string InBuildReference, Func<string, string> ResolutionDelegate, out IEnumerable<string> OutBuildPaths, out string OutBuildName)
		{
			return Source.ResolveBuildReferenceDefault(InBuildReference, ResolutionDelegate, out OutBuildPaths, out OutBuildName);
		}
	}

	internal sealed class DefaultBuildDiscoverer : IBuildDiscoverer
	{
		private readonly UnrealBuildSource Source;

		public DefaultBuildDiscoverer(UnrealBuildSource InSource)
		{
			Source = InSource;
		}

		public IEnumerable<IBuild> DiscoverBuilds(UnrealTargetPlatform InPlatform, UnrealTargetConfiguration InConfiguration)
		{
			return Source.DiscoverBuildsDefault(InPlatform, InConfiguration);
		}
	}
}
