// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json.Serialization;

namespace UnrealBuildTool.Serialization;

[JsonSourceGenerationOptions(UseStringEnumConverter = true)]
[JsonSerializable(typeof(ActionHistoryLayerData))]
[JsonSerializable(typeof(PrecompiledManifestWithRelativePaths))]
internal partial class UnrealBuildToolJsonSerializerContext : JsonSerializerContext
{
}
