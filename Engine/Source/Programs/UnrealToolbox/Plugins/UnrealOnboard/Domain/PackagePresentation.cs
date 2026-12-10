// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A package type's card-detail display model — the typed, parse-time data its catalog card renders, resolved to
/// a view by type (the leg-config pattern, applied to cards). Generic catalog code carries the base and never
/// inspects a concrete presentation.
/// </summary>
abstract record PackagePresentation;

/// <summary>The Perforce boarding-pass card detail — shows the target stream.</summary>
record BoardingPassPresentation(string Stream) : PackagePresentation;
