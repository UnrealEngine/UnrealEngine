// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	class ToolMigrationEntry
	{
		public ToolId UgsToolId { get; set; }
		public ToolId HordeToolId { get; set; }
		public string DisplayName { get; set; } = String.Empty;
	}

	class ToolMigrationSettings
	{
		public List<ToolMigrationEntry> Migrations { get; set; } = new List<ToolMigrationEntry>();
	}
}
