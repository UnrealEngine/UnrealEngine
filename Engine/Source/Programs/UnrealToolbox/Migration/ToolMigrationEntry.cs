// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json.Serialization;
using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	// Supplied by a UGS tool definition, which is the only thing that activates a migration.
	class ToolMigrationEntry
	{
		public ToolId UgsToolId { get; set; }
		public ToolId TargetToolId { get; set; }
		public ToolSourceKind? TargetSourceKind { get; set; }
		public string? TargetSourceDetail { get; set; }
		public string DisplayName { get; set; } = String.Empty;

		[JsonIgnore]
		public string TargetSourceLabel => TargetSourceKind switch
		{
			ToolSourceKind.Horde => "Horde",
			ToolSourceKind.GitHub => "GitHub",
			ToolSourceKind.External => TargetSourceDetail ?? "External marketplace",
			_ => "Toolbox",
		};

		public ToolMigrationEntry Normalize()
		{
			if (String.IsNullOrEmpty(UgsToolId.ToString()) || String.IsNullOrEmpty(TargetToolId.ToString()) || TargetToolId == UgsToolId
				|| TargetSourceKind is not (ToolSourceKind.Horde or ToolSourceKind.GitHub or ToolSourceKind.External))
			{
				throw new InvalidDataException("A migration requires distinct source and target tool IDs and a supported target source kind.");
			}
			// Tool links reject control characters, so a detail with one could never be opened
			if ((TargetSourceKind != ToolSourceKind.Horde || TargetSourceDetail != null) && (String.IsNullOrWhiteSpace(TargetSourceDetail) || TargetSourceDetail.Any(Char.IsControl)))
			{
				throw new InvalidDataException("GitHub and external migrations require an exact target source detail. A supplied detail cannot be empty or contain control characters.");
			}
			return new ToolMigrationEntry
			{
				UgsToolId = UgsToolId,
				TargetToolId = TargetToolId,
				TargetSourceKind = TargetSourceKind,
				TargetSourceDetail = TargetSourceDetail,
				DisplayName = DisplayName,
			};
		}

		public bool MatchesTarget(ToolId id, ToolSourceInfo? source)
			=> id == TargetToolId && source != null && source.Kind == TargetSourceKind
				&& (TargetSourceDetail == null || String.Equals(source.Detail, TargetSourceDetail, StringComparison.Ordinal));

		public bool SameMapping(ToolMigrationEntry other)
			=> UgsToolId == other.UgsToolId && TargetToolId == other.TargetToolId && TargetSourceKind == other.TargetSourceKind
				&& String.Equals(TargetSourceDetail, other.TargetSourceDetail, StringComparison.Ordinal);
	}
}
