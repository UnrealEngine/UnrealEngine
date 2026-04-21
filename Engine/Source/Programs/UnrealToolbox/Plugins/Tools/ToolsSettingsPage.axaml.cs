// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;

namespace UnrealToolbox.Plugins.Tools
{
	partial class ToolsSettingsPage : UserControl
	{
		public ToolsSettingsPage()
			: this(SettingsContext.Default, null)
		{
		}

		public ToolsSettingsPage(SettingsContext _, ToolsPlugin? plugin)
		{
			InitializeComponent();
			DataContext = new ToolsSettingsViewModel(plugin);
		}
	}
}
