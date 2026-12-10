// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The load outcome of one configured catalog source (REQ-PCM-10). <see cref="Degraded"/> is a prior good load
/// retained after a failed reload (D-A-1b); <see cref="Failed"/> is a source that never loaded or is currently
/// unreachable/unparseable; <see cref="Empty"/> is a source that loaded but contributes no listable entries.
/// </summary>
enum CatalogSourceState
{
	Loaded,
	Degraded,
	Failed,
	Empty,
}

/// <summary>
/// Per-source load status for the settings UI: the configured depot path, its <see cref="State"/>, and the optional
/// top-level <see cref="Label"/> captured from the last successful load. <see cref="Label"/> is null for a source
/// that has never loaded or whose manifest carries no label (the UI falls back to the depot path).
/// </summary>
sealed record CatalogSourceStatus(string DepotPath, CatalogSourceState State, string? Label);
