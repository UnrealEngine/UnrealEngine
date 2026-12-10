// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The type-specific card detail a source produces by <b>hydrating</b> a listed entry (D-PCM-7) — the pieces a
/// thin-index card is missing until its ticket is fetched and parsed. Generic: it carries the base
/// <see cref="PackagePresentation"/>/<see cref="PackageDetail"/> the catalog already renders by type, so the
/// hydration path stays free of any transport or schema specifics.
/// </summary>
record HydratedCard(PackagePresentation? Presentation, PackageDetail? Detail);
