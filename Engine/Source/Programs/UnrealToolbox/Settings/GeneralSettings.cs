// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	enum AppTheme
	{
		System,
		Light,
		Dark
	}

	class GeneralSettings
	{
		public AppTheme Theme { get; set; } = AppTheme.Dark;
		public string? ManagedToolsRoot { get; set; }
		public bool AlwaysUseGlobalManagedToolsRoot { get; set; } = true;
	}
}
