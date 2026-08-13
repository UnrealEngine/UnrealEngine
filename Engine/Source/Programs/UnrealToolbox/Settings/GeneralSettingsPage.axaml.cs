// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Microsoft.Extensions.DependencyInjection;
using UnrealToolbox.Plugins.GitHubMarketplace;

namespace UnrealToolbox
{
	partial class GeneralSettingsPage : UserControl, IDisposable
	{
		readonly GeneralSettingsViewModel _viewModel;

		public GeneralSettingsPage()
			: this(SettingsContext.Default)
		{
		}

		public GeneralSettingsPage(SettingsContext context)
		{
			InitializeComponent();

			_viewModel = new GeneralSettingsViewModel(context);

			DataContext = _viewModel;

			GitHubMarketplacePlugin? gitHubMarketplacePlugin = context.ServiceProvider.GetServices<IToolboxPlugin>().OfType<GitHubMarketplacePlugin>().SingleOrDefault();
			if (gitHubMarketplacePlugin != null)
			{
				_gitHubMarketplaceSettings.Content = gitHubMarketplacePlugin.CreateSettingsPage(context);
				_gitHubMarketplaceSettings.IsVisible = true;
			}
		}

		public void Dispose()
		{
			_viewModel.Dispose();
		}
	}
}
