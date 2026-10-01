// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	class ToolMigrationAttempt
	{
		public ToolMigrationEntry Entry { get; set; } = new ToolMigrationEntry();
	}

	class ToolMigrationState
	{
		public List<ToolMigrationAttempt> Pending { get; set; } = new List<ToolMigrationAttempt>();
	}
}
