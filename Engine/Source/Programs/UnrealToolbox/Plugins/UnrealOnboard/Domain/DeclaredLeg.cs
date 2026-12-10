// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json.Nodes;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// One leg a travel package declares, as data. <see cref="Type"/> maps exactly 1:1 to one compiled leg class — a
/// keyed lookup, not a poll over candidates; <see cref="Id"/> names this entry within the package and is what other
/// entries' <see cref="DependsOn"/> reference (the execution order, which the declaration order does not imply).
/// <para>
/// <see cref="Config"/> is the declaring leg type's own payload, opaque to generic code — only that leg type reads
/// its shape (D-LC-9). Null means the leg declares no configuration.
/// </para>
/// </summary>
record DeclaredLeg(string Type, string Id, IReadOnlyList<string> DependsOn, JsonNode? Config);
