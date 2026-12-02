// Copyright Epic Games, Inc. All Rights Reserved.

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
