// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	sealed record class ToolNotice(string Title, string Body);

	sealed class ToolNoticeSettings
	{
		public Dictionary<string, ToolNotice> DisplayedNotices { get; set; } = new Dictionary<string, ToolNotice>(StringComparer.Ordinal);
	}
}
