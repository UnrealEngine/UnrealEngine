// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using UnrealGameSync;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// Covers the transitive dependency resolver shared by the CLI and GUI, plus the platform
	/// filter that prevents Horde tools for another host from appearing as available UGS tools.
	/// </summary>
	public class ToolUpdateMonitorTests
	{
		static readonly IReadOnlySet<string> s_windowsX64Rids = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
		{
			"any",
			"win",
			"win-x64",
		};

		static ToolInfo Make(Guid id, params Guid[] deps)
		{
			ToolInfo info = new ToolInfo(id, $"Tool-{id:N}", "desc", "rev");
			info.DependsOnToolIds = new HashSet<Guid>(deps);
			return info;
		}

		[Fact]
		public void FindEnabledToolsEmptyInputReturnsEmpty()
		{
			HashSet<Guid> input = new HashSet<Guid>();
			List<ToolInfo> tools = new List<ToolInfo>();
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Empty(result);
		}

		[Fact]
		public void FindEnabledToolsSingleNoDepsReturnsItself()
		{
			Guid a = Guid.NewGuid();
			HashSet<Guid> input = new HashSet<Guid> { a };
			List<ToolInfo> tools = new List<ToolInfo> { Make(a) };
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Single(result);
			Assert.Contains(a, result);
		}

		[Fact]
		public void FindEnabledToolsDirectDependencyPullsBoth()
		{
			Guid a = Guid.NewGuid();
			Guid b = Guid.NewGuid();
			HashSet<Guid> input = new HashSet<Guid> { a };
			List<ToolInfo> tools = new List<ToolInfo> { Make(a, b), Make(b) };
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Equal(2, result.Count);
			Assert.Contains(a, result);
			Assert.Contains(b, result);
		}

		[Fact]
		public void FindEnabledToolsTransitiveChainResolvesAll()
		{
			// A -> B -> C
			Guid a = Guid.NewGuid();
			Guid b = Guid.NewGuid();
			Guid c = Guid.NewGuid();
			HashSet<Guid> input = new HashSet<Guid> { a };
			List<ToolInfo> tools = new List<ToolInfo>
			{
				Make(a, b),
				Make(b, c),
				Make(c),
			};
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Equal(new HashSet<Guid> { a, b, c }, result);
		}

		[Fact]
		public void FindEnabledToolsDiamondDepsNoDuplicates()
		{
			// root -> {b, c}; b -> d; c -> d -- d should appear once.
			Guid root = Guid.NewGuid();
			Guid b = Guid.NewGuid();
			Guid c = Guid.NewGuid();
			Guid d = Guid.NewGuid();
			HashSet<Guid> input = new HashSet<Guid> { root };
			List<ToolInfo> tools = new List<ToolInfo>
			{
				Make(root, b, c),
				Make(b, d),
				Make(c, d),
				Make(d),
			};
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Equal(4, result.Count);
			Assert.Equal(new HashSet<Guid> { root, b, c, d }, result);
		}

		[Fact]
		public void FindEnabledToolsCycleTerminatesAndIncludesBoth()
		{
			// A -> B and B -> A. The Add()-guarded recursion must not infinite-loop.
			Guid a = Guid.NewGuid();
			Guid b = Guid.NewGuid();
			HashSet<Guid> input = new HashSet<Guid> { a };
			List<ToolInfo> tools = new List<ToolInfo> { Make(a, b), Make(b, a) };
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Equal(new HashSet<Guid> { a, b }, result);
		}

		[Fact]
		public void FindEnabledToolsMissingDependencyToolIsSilentlySkipped()
		{
			// A declares a dep on a Guid that has no matching ToolInfo in the catalog.
			// Resolver should still include A but skip the missing dep.
			Guid a = Guid.NewGuid();
			Guid missing = Guid.NewGuid();
			HashSet<Guid> input = new HashSet<Guid> { a };
			List<ToolInfo> tools = new List<ToolInfo> { Make(a, missing) };
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Single(result);
			Assert.Contains(a, result);
		}

		[Fact]
		public void FindEnabledToolsInputGuidWithoutMatchingToolNotIncluded()
		{
			Guid orphan = Guid.NewGuid();
			HashSet<Guid> input = new HashSet<Guid> { orphan };
			List<ToolInfo> tools = new List<ToolInfo>();
			HashSet<Guid> result = new HashSet<Guid>();

			ToolUpdateMonitor.FindEnabledTools(input, tools, result);

			Assert.Empty(result);
		}

		[Fact]
		public void PlatformRestrictionOmittedKeepsToolVisibleOnEveryHost()
		{
			Assert.True(ToolUpdateMonitor.IsPlatformSupported(null, s_windowsX64Rids));
		}

		[Theory]
		[InlineData("any")]
		[InlineData("win")]
		[InlineData("win-x64")]
		[InlineData("WIN-X64")]
		public void MatchingPlatformKeepsToolVisibleOnHost(string platform)
		{
			Assert.True(ToolUpdateMonitor.IsPlatformSupported(new[] { platform }, s_windowsX64Rids));
		}

		[Fact]
		public void PlatformListWithOneMatchingRidKeepsToolVisibleOnHost()
		{
			Assert.True(ToolUpdateMonitor.IsPlatformSupported(new[] { "osx-arm64", "win-x64" }, s_windowsX64Rids));
		}

		[Theory]
		[InlineData("osx")]
		[InlineData("osx-arm64")]
		[InlineData("linux-x64")]
		public void NonMatchingPlatformHidesToolFromHost(string platform)
		{
			Assert.False(ToolUpdateMonitor.IsPlatformSupported(new[] { platform }, s_windowsX64Rids));
		}

		[Fact]
		public void EmptyPlatformRestrictionHidesToolFromEveryHost()
		{
			Assert.False(ToolUpdateMonitor.IsPlatformSupported(Array.Empty<string>(), s_windowsX64Rids));
		}
	}
}
