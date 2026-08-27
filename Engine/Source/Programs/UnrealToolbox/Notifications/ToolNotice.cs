// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	sealed record class ToolNotice(string Title, string Body);

	sealed class ToolNoticeSettings
	{
		public Dictionary<string, ToolNotice> DisplayedNotices { get; set; } = new Dictionary<string, ToolNotice>(StringComparer.Ordinal);
	}
}
