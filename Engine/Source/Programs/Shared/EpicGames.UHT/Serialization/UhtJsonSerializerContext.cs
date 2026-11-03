// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json.Serialization;

namespace EpicGames.UHT.Serialization;

/// <summary>
/// Source-generated serialization metadata for UnrealHeaderTool's JSON outputs, so reading and
/// writing them needs no reflection. Public because UnrealBuildTool reads these same files.
/// </summary>
[JsonSourceGenerationOptions(WriteIndented = true)]
[JsonSerializable(typeof(UhtModuleClasses))]
public partial class UhtJsonSerializerContext : JsonSerializerContext
{
}
