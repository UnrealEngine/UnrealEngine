// Copyright Epic Games, Inc. All Rights Reserved.

using CommunityToolkit.Mvvm.ComponentModel;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A contributed settings section, rendered to its view by type via <c>DataTemplate</c> when stacked on a Settings
/// category page. The host names no concrete section type — a new contributor is one <c>DataTemplate</c> entry plus a
/// list entry on its category (the plugin's extension pattern, REQ-STM-8).
/// </summary>
abstract partial class SettingsSectionViewModel : ObservableObject
{
	/// <summary>Section heading shown above the section's content on its category page.</summary>
	public abstract string Title { get; }
}
