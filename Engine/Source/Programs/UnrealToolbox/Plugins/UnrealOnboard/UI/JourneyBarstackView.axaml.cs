// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	partial class JourneyBarstackView : UserControl
	{
		public JourneyBarstackView()
		{
			InitializeComponent();
		}

		protected override void OnDataContextChanged(EventArgs e)
		{
			base.OnDataContextChanged(e);
			_segments.Children.Clear();
			_segments.ColumnDefinitions.Clear();
			if (DataContext is not JourneyBarstackViewModel bar)
			{
				return;
			}
			foreach (JourneyBarstackSegment segment in bar.Segments.Where(segment => segment.Fraction > 0))
			{
				string key = segment.Label switch
				{
					"Completed" or "Retained" or "Workspace" => "BarRetained",
					"Harvested" => "BarHarvested",
					"PreFetched" or "Needed" => "BarPreFetched",
					"LineEnd-Fix" => "BarLineEndFix",
					"Storage" => "BarStorage",
					"Perforce" => "BarPerforce",
					"Used" => "BarUsed",
					_ => "BarNeutral",
				};
				Border fill = new Border
				{
					Background = this.TryFindResource(key, out object? resource) && resource is IBrush brush ? brush : Brushes.Gray,
					ClipToBounds = true,
					Child = new TextBlock
					{
						Text = segment.Label,
						Foreground = Brushes.White,
						Margin = new Thickness(5, 0),
						FontSize = 12,
						VerticalAlignment = VerticalAlignment.Center,
						TextTrimming = TextTrimming.CharacterEllipsis,
					},
				};
				ToolTip.SetTip(fill, segment.Detail);
				Grid.SetColumn(fill, _segments.ColumnDefinitions.Count);
				_segments.ColumnDefinitions.Add(new ColumnDefinition(new GridLength(segment.Fraction, GridUnitType.Star)));
				_segments.Children.Add(fill);
			}
		}
	}
}
