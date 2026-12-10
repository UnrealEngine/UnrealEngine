// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
