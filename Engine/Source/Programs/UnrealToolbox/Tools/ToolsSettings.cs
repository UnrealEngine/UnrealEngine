// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
