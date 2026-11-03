// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json.Serialization;
using UnrealBuildTool.Manifests;

namespace UnrealBuildTool.Serialization;

// UE59: upstream's context also serializes ActionHistoryLayerData and PrecompiledManifestWithRelativePaths, which 5.9 still
// writes through reflection; only the native-class manifest (59515916) uses source-generated serialization here.
[JsonSourceGenerationOptions(UseStringEnumConverter = true)]
[JsonSerializable(typeof(NativeClassManifest))]
internal partial class UnrealBuildToolJsonSerializerContext : JsonSerializerContext
{
}
