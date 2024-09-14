// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using System.Diagnostics;
using Avalonia.Platform.Storage;
using CommunityToolkit.Mvvm.ComponentModel;

namespace HordeTrayApp.Plugins.HordeProxy
{
	partial class HordeProxySettingsViewModel : ObservableObject
	{
		readonly HordeProxyPlugin? _plugin;

		[ObservableProperty]
		bool _enabled;

		[ObservableProperty]
		int _port;

		[ObservableProperty]
		string _status = String.Empty;

		public HordeProxySettingsViewModel(HordeProxyPlugin? plugin)
		{
			_plugin = plugin;
			if (_plugin != null)
			{
				Status = _plugin.Status;
				_plugin.OnStatusChanged += OnStatusChanged;
			}

			HordeProxySettings settings = plugin?.Settings ?? new HordeProxySettings();
			_enabled = settings.Enabled;
			_port = settings.Port;
		}

		void OnStatusChanged()
			=> Status = _plugin?.Status ?? String.Empty;

		protected override void OnPropertyChanged(PropertyChangedEventArgs e)
		{
			base.OnPropertyChanged(e);

			if (_plugin != null)
			{
				HordeProxySettings settings = new HordeProxySettings();

				settings.Enabled = Enabled;
				settings.Port = Port;

				_plugin.UpdateSettings(settings);
			}
		}
	}
}
