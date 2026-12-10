// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json.Serialization;

namespace UnrealBuildBase.DirectoryScanning;

/// <summary>
/// Source-generated serialization metadata for saved directory scans, so that reading and writing them needs no
/// reflection.
/// </summary>
[JsonSourceGenerationOptions(RespectNullableAnnotations = true)]
[JsonSerializable(typeof(SavedDirectoryScan))]
internal sealed partial class DirectoryScanningJsonSerializerContext : JsonSerializerContext
{
}
