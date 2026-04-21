// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;

namespace UnrealToolbox.Plugins.UnrealGameSyncMarketplace
{
	partial class UnrealGameSyncMarketplaceSettingsPage : UserControl
	{
		public UnrealGameSyncMarketplaceSettingsPage()
			: this(null)
		{
		}

		public UnrealGameSyncMarketplaceSettingsPage(UnrealGameSyncMarketplacePlugin? _)
		{
			InitializeComponent();

			DataContext = new UnrealGameSyncMarketplaceSettingsViewModel();
		}
	}
}
