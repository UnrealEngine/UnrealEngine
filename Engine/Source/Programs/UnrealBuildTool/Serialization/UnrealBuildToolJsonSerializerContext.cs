// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json.Serialization;
using UnrealBuildTool.Manifests;

namespace UnrealBuildTool.Serialization;

[JsonSourceGenerationOptions(UseStringEnumConverter = true)]
[JsonSerializable(typeof(ActionHistoryLayerData))]
[JsonSerializable(typeof(NativeClassManifest))]
[JsonSerializable(typeof(PrecompiledManifestWithRelativePaths))]
internal partial class UnrealBuildToolJsonSerializerContext : JsonSerializerContext
{
}
