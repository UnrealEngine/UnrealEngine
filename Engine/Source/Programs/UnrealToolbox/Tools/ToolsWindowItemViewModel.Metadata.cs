// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	partial class ToolsWindowItemViewModel
	{
		public bool IsMetadataOnly
		{
			get
			{
				bool metadataOnly = false;
				GetMetadataItemState(ref metadataOnly);
				return metadataOnly;
			}
		}

		public bool CanTogglePin
		{
			get
			{
				bool canToggle = true;
				GetMetadataPinState(ref canToggle);
				return canToggle;
			}
		}

		public ToolId? NativeToolId => IsMetadataOnly ? null : _item.Id;
		public void ShowMetadataDetails() => ShowMetadataDetailsCore();

		partial void GetMetadataItemState(ref bool metadataOnly);
		partial void GetMetadataPinState(ref bool canToggle);
		partial void TryToggleMetadataPin(ref bool handled);
		partial void ApplyItemMetadata();
		partial void ShowMetadataDetailsCore();
	}
}
