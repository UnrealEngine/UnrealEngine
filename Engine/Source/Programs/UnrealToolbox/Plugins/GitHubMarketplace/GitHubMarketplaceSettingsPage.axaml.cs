// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;

namespace UnrealToolbox.Plugins.GitHubMarketplace
{
	partial class GitHubMarketplaceSettingsPage : UserControl
	{
		public GitHubMarketplaceSettingsPage()
			: this(SettingsContext.Default, null)
		{
		}

		public GitHubMarketplaceSettingsPage(SettingsContext context, GitHubMarketplacePlugin? plugin)
		{
			InitializeComponent();

			DataContext = new GitHubMarketplaceSettingsViewModel(context, plugin);
		}
	}
}
