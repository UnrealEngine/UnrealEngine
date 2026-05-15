// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using CommunityToolkit.Mvvm.ComponentModel;

namespace UnrealToolbox.Plugins.Tools
{
	partial class ToolsSettingsViewModel : ObservableObject
	{
		readonly ToolsPlugin? _plugin;

		[ObservableProperty]
		bool _autoUpdate;

		public ToolsSettingsViewModel(ToolsPlugin? plugin)
		{
			_plugin = plugin;

			_autoUpdate = plugin?.ToolCatalog.AutoUpdate ?? true;
		}

		public void OpenTools()
		{
			_plugin?.OpenTools();
		}

		protected override void OnPropertyChanged(PropertyChangedEventArgs e)
		{
			base.OnPropertyChanged(e);

			if (_plugin != null)
			{
				_plugin.ToolCatalog.AutoUpdate = AutoUpdate;
			}
		}
	}
}
