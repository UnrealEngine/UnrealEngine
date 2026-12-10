// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

			List<IToolboxPlugin> plugins = context.ServiceProvider.GetServices<IToolboxPlugin>().ToList();
			foreach (IFixedMarketplaceSettingsProvider provider in plugins.OfType<IFixedMarketplaceSettingsProvider>())
			{
				_fixedMarketplaceSettings.Children.Add(provider.CreateMarketplaceSettings(context));
			}

			GitHubMarketplacePlugin? gitHubMarketplacePlugin = plugins.OfType<GitHubMarketplacePlugin>().SingleOrDefault();
			if (gitHubMarketplacePlugin != null)
			{
				_gitHubMarketplaceSettings.Content = gitHubMarketplacePlugin.CreateSettingsPage(context);
				_gitHubMarketplaceSettings.IsVisible = true;
			}
			_marketplaceSettings.IsVisible = _fixedMarketplaceSettings.Children.Count > 0 || gitHubMarketplacePlugin != null;

			AddRestrictedSettings(context);
		}

		// A Restricted build can add rows to _restrictedSettings. Without an implementation the call compiles out.
		partial void AddRestrictedSettings(SettingsContext context);

		public void Dispose()
		{
			_viewModel.Dispose();
		}
	}
}
