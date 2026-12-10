// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet;

namespace UE
{
	public class CookByTheBookCacheSettings : CookByTheBook
	{
		// The cooker reads [CookPlatformDataCacheSettings] from the Editor config (GEditorIni) and raises any value below 2 to 2.
		// A command-line override leaves the project's checked-in ini files untouched, so an aborted run leaves nothing behind.
		private const string DataCacheSettingOverride = " -ini:Editor:[CookPlatformDataCacheSettings]:Texture2D=2";

		public CookByTheBookCacheSettings(UnrealTestContext InContext) : base(InContext)
		{
			BaseEditorCommandLine += DataCacheSettingOverride;
		}
	}
}
