// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;

namespace UnrealToolbox.Plugins.UnrealOnboard;

partial class CatalogView : UserControl
{
	public CatalogView()
	{
		InitializeComponent();
	}

	// The Discover carousels and the Browse list share one CatalogViewModel.SelectedEntry. SelectedItem is bound
	// OneWay (the view-model drives the highlight); a real user pick flows back here, so a list whose source lacks
	// the selected entry shows no selection without writing null over the shared selection.
	void OnEntrySelected(object? sender, SelectionChangedEventArgs e)
	{
		if (e.AddedItems.Count > 0 && e.AddedItems[0] is CatalogEntryViewModel entry && DataContext is CatalogViewModel vm)
		{
			vm.SelectedEntry = entry;
		}
	}
}
