// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>
	/// A profile choice in a tool's launch menu.
	/// </summary>
	class ProfileItemViewModel
	{
		readonly IToolProfileCatalogItem _item;
		readonly ToolLaunchProfile _profile;

		public ProfileItemViewModel(IToolProfileCatalogItem item, ToolLaunchProfile profile, bool isSelected, bool isEnabled = true)
		{
			_item = item;
			_profile = profile;
			IsSelected = isSelected;
			IsEnabled = isEnabled;
		}

		public ToolLaunchProfileId Id => _profile.Id;
		public string Name => _profile.Name;
		public bool IsSelected { get; }
		public bool IsEnabled { get; }

		/// <summary>
		/// Saves this choice without launching it. The catalog rejects stale profile identities.
		/// </summary>
		public void Select() => _item.SelectProfile(_profile.Id);
	}
}
