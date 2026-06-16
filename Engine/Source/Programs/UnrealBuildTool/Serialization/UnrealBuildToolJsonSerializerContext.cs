// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json.Serialization;

namespace UnrealBuildTool.Serialization;

[JsonSourceGenerationOptions(UseStringEnumConverter = true)]
[JsonSerializable(typeof(ActionHistoryLayerData))]
internal partial class UnrealBuildToolJsonSerializerContext : JsonSerializerContext
{
}
