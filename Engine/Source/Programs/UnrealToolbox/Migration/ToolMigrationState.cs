// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
