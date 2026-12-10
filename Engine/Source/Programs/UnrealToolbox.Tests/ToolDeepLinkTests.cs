// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Horde.Tools;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	// Links arrive from browsers and from UGS, so only the exact grammar opens anything, and never a lookalike tool.
	public class ToolDeepLinkTests
	{
		[Fact]
		public void HordeLinkNamesTheToolAndSource()
		{
			ToolDeepLink? link = ToolDeepLink.TryParse(new Uri("unreal-toolbox://tools/example-tool?source=Horde"));

			Assert.Equal(new ToolDeepLink(new ToolId("example-tool"), ToolSourceKind.Horde, null), link);
		}

		// The second form is exactly what UGS builds (ToolboxMapping.GetUrl), so the two sides agree on encoding.
		[Theory]
		[InlineData("unreal-toolbox://tools/sample-tool?detail=Example%20Marketplace%20(example-org%2Fexample-marketplace)&source=External")]
		[InlineData("unreal-toolbox://tools/sample-tool?source=External&detail=Example%20Marketplace%20%28example-org%2Fexample-marketplace%29")]
		public void ExternalLinkCarriesTheExactDecodedSourceDetail(string url)
		{
			ToolDeepLink? link = ToolDeepLink.TryParse(new Uri(url));

			Assert.Equal(new ToolDeepLink(new ToolId("sample-tool"), ToolSourceKind.External, "Example Marketplace (example-org/example-marketplace)"), link);
		}

		[Theory]
		[InlineData("unreal-onboard://tools/example-tool?source=Horde")]
		[InlineData("unreal-toolbox://install/example-tool?source=Horde")]
		[InlineData("unreal-toolbox://tools.example.com/example-tool?source=Horde")]
		[InlineData("unreal-toolbox://user@tools/example-tool?source=Horde")]
		[InlineData("unreal-toolbox://tools:80/example-tool?source=Horde")]
		[InlineData("unreal-toolbox://tools/example-tool?source=Horde#install")]
		[InlineData("unreal-toolbox://tools/?source=Horde")]
		[InlineData("unreal-toolbox://tools/example-tool/?source=Horde")]
		[InlineData("unreal-toolbox://tools/horde/cmd?source=Horde")]
		[InlineData("unreal-toolbox://tools/horde%2Fcmd?source=Horde")]
		[InlineData("unreal-toolbox://tools/example-tool%22%20-Close?source=Horde")]
		[InlineData("unreal-toolbox://tools/horde!cmd?source=Horde")]
		[InlineData("unreal-toolbox://tools/.example-tool?source=Horde")]
		[InlineData("unreal-toolbox://tools/example-tool")]
		[InlineData("unreal-toolbox://tools/example-tool?")]
		[InlineData("unreal-toolbox://tools/example-tool?source=1")]
		[InlineData("unreal-toolbox://tools/example-tool?source=Horde,GitHub")]
		[InlineData("unreal-toolbox://tools/example-tool?source=UnrealGameSync")]
		[InlineData("unreal-toolbox://tools/example-tool?source=Horde&source=GitHub")]
		[InlineData("unreal-toolbox://tools/example-tool?Source=Horde")]
		[InlineData("unreal-toolbox://tools/example-tool?source=Horde&install=true")]
		[InlineData("unreal-toolbox://tools/example-tool?source=Horde&detail")]
		[InlineData("unreal-toolbox://tools/example-tool?source=Horde&detail=")]
		[InlineData("unreal-toolbox://tools/example-tool?source=GitHub")]
		[InlineData("unreal-toolbox://tools/example-tool?source=External")]
		[InlineData("unreal-toolbox://tools/example-tool?source=External&detail=%20")]
		[InlineData("unreal-toolbox://tools/example-tool?source=External&detail=Studio%0Atools")]
		[InlineData("unreal-toolbox://tools/example-tool?source=UnrealGameSync&detail=Studio%20tools")]
		[InlineData("unreal-toolbox://tools/example-tool?source=1&detail=Studio%20tools")]
		[InlineData("unreal-toolbox://tools/example-tool?source=Horde,GitHub&detail=Studio%20tools")]
		[InlineData("unreal-toolbox://tools/example-tool?source=%20Horde")]
		public void AnythingOutsideTheGrammarIsRejected(string url)
		{
			Assert.Null(ToolDeepLink.TryParse(new Uri(url)));
		}

		[Fact]
		public void OnlyTheExpectedSourceMatches()
		{
			ToolDeepLink horde = new ToolDeepLink(new ToolId("example-tool"), ToolSourceKind.Horde, null);
			ToolDeepLink external = new ToolDeepLink(new ToolId("example-tool"), ToolSourceKind.External, "Studio tools");

			Assert.True(horde.Matches(new Item("example-tool", new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com"))));
			Assert.False(horde.Matches(new Item("example-tool", new ToolSourceInfo(ToolSourceKind.GitHub, "Horde"))));
			Assert.False(horde.Matches(new Item("example-tool", null)));
			Assert.False(horde.Matches(new Item("example-tool2", new ToolSourceInfo(ToolSourceKind.Horde, "Horde"))));
			Assert.True(external.Matches(new Item("example-tool", new ToolSourceInfo(ToolSourceKind.External, "Studio tools"))));
			Assert.False(external.Matches(new Item("example-tool", new ToolSourceInfo(ToolSourceKind.External, "studio tools"))));
		}

		sealed class Item(string id, ToolSourceInfo? source) : IToolCatalogItem
		{
			public ToolId Id => new ToolId(id);
			public string Name => id;
			public string Description => String.Empty;
			public ToolSourceInfo? Source => source;
			public CurrentToolDeploymentInfo? Current => null;
			public ToolDeploymentInfo? Latest => null;
			public bool IsInstallReady => false;
			public PendingToolDeploymentInfo? Pending => null;
			public IReadOnlyList<string> DependencyNames => Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames => Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions => Array.Empty<ToolExtensionInfo>();
			public bool IsPinned => false;
			public int PinOrder => 0;
#pragma warning disable CS0067
			public event Action? OnItemChanged;
#pragma warning restore CS0067
			public void Install() { }
			public void Uninstall() { }
			public void Cancel() { }
			public void Run() { }
			public void OpenDirectory() { }
		}
	}
}
