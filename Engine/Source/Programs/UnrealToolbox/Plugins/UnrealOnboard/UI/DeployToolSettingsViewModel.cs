// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using CommunityToolkit.Mvvm.ComponentModel;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The deploy leg's settings section: the editable tool-identity descriptor (D-STM-2) — the Horde tool id (a visible,
/// editable default) and an optional pinned deployment id (empty = latest). Identity only; the cache list/sizes/clear
/// live in the Tools tab (the user-confirmed split). Edits persist to the plugin store and seed the next journey's
/// requirement (OQ-LC-1: the deploy action's setting for MVP).
/// </summary>
partial class DeployToolSettingsViewModel : SettingsSectionViewModel
{
	readonly IUnrealOnboardCoordinator _coordinator;

	public override string Title => "Deploy tool";

	// Seeded from the persisted descriptor; a write-back fires on edit. Pin "unset" is null, never "" (REQ-STM-NF-2);
	// the placeholder hint lives in the view, not the data.
	[ObservableProperty]
	string _toolId;

	[ObservableProperty]
	string? _pinnedDeploymentId;

	public DeployToolSettingsViewModel(IUnrealOnboardCoordinator coordinator)
	{
		_coordinator = coordinator;
		_toolId = coordinator.DeployToolId;
		_pinnedDeploymentId = coordinator.DeployToolPinnedDeploymentId;
	}

	// Persist a non-blank tool id (an empty id is never a valid identity, so it is not written — the last good value
	// stands); the pin persists as null when blank.
	partial void OnToolIdChanged(string value)
	{
		string trimmed = value?.Trim() ?? "";
		if (trimmed.Length > 0)
		{
			_coordinator.DeployToolId = trimmed;
		}
	}

	partial void OnPinnedDeploymentIdChanged(string? value)
	{
		string? trimmed = string.IsNullOrWhiteSpace(value) ? null : value.Trim();
		_coordinator.DeployToolPinnedDeploymentId = trimmed;
	}
}
