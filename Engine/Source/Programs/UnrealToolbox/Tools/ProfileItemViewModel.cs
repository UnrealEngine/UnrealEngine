// Copyright Epic Games, Inc. All Rights Reserved.

using System.Windows.Input;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;

namespace UnrealToolbox
{
	/// <summary>
	/// View model for a single launch profile within a tool.
	/// </summary>
	partial class ProfileItemViewModel : ObservableObject
	{
		readonly IToolProfileCatalogItem _item;
		readonly ToolLaunchProfile _profile;

		public ProfileItemViewModel(IToolProfileCatalogItem item, ToolLaunchProfile profile, bool isEnabled = true)
		{
			_item = item;
			_profile = profile;
			IsEnabled = isEnabled;
			RunCommand = new RelayCommand(Run);
		}

		/// <summary>
		/// The display name of the profile.
		/// </summary>
		public string Name => _profile.Name;

		/// <summary>
		/// Whether the profile can be launched. False while an install or uninstall operation is in progress.
		/// Profiles are rebuilt on every item change, so this does not need change notification.
		/// </summary>
		public bool IsEnabled { get; }

		/// <summary>
		/// Command to run this profile.
		/// </summary>
		public ICommand RunCommand { get; }

		/// <summary>
		/// Runs this specific profile.
		/// </summary>
		public void Run()
		{
			if (IsEnabled)
			{
				_item.RunProfile(_profile.Id);
			}
		}
	}
}
