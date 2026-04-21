// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using FluentAvalonia.UI.Controls;

namespace UnrealToolbox.Plugins.GitHubMarketplace
{
	class GitHubMarketplacePlugin : ToolboxPluginBase
	{
		public GitHubToolMarketplace Marketplace { get; }

		public override string Name => "GitHub Marketplaces";

		public override IconSource Icon => new SymbolIconSource() { Symbol = Symbol.Globe };

		public GitHubMarketplacePlugin(GitHubToolMarketplace marketplace)
		{
			Marketplace = marketplace;
		}

		public override bool HasSettingsPage()
			=> true;

		public override Control CreateSettingsPage(SettingsContext context)
			=> new GitHubMarketplaceSettingsPage(context, this);
	}
}
