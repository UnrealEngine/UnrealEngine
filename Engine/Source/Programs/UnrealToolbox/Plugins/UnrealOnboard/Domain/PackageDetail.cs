// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A package type's detail-pane display model: the typed, parse-time data its list-detail view renders,
/// resolved to a view by type (parallel to <see cref="PackagePresentation"/>, which drives the card). Generic
/// catalog code carries the base and never inspects a concrete detail; an entry with no type-specific detail
/// carries null.
/// </summary>
abstract record PackageDetail;

/// <summary>
/// The boarding-pass detail — carries the estimated workspace build size (bytes) for the disk-space view, or null
/// when the pass does not supply one.
/// </summary>
record BoardingPassDetail(long? BuiltBytes) : PackageDetail;
