// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	class ToolsSettings
	{
		public bool ShowInstalledOnly { get; set; }
		public int SelectedStatusIndex { get; set; }
		public int SelectedSortIndex { get; set; }
		public bool GroupInstalledFirst { get; set; } = true;
		public bool IsGridView { get; set; }
	}
}
