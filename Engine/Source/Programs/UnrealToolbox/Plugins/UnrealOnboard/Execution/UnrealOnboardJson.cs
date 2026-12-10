// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Text.Json.Serialization;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The plugin's shared <see cref="JsonSerializerOptions"/>, mirroring the host <c>JsonConfig</c> convention
/// (camelCase, case-insensitive read, null-skipping writes, trailing commas, indented, enums by name).
/// <see cref="LogOptions"/> is the same convention with indentation off for the JSONL <c>output.log</c>.
/// </summary>
static class UnrealOnboardJson
{
	public static readonly JsonSerializerOptions Options = new JsonSerializerOptions
	{
		PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
		PropertyNameCaseInsensitive = true,
		DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
		AllowTrailingCommas = true,
		WriteIndented = true,
		Converters = { new JsonStringEnumConverter() },
	};

	// output.log is one JSON object per line; indentation would break the line reader.
	public static readonly JsonSerializerOptions LogOptions = new JsonSerializerOptions(Options) { WriteIndented = false };
}
