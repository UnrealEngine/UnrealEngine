// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json.Serialization;

namespace UnrealToolbox
{
	sealed record ToolboxTelemetryEvent(
		[property: JsonPropertyName("eventName")] string EventName,
		[property: JsonPropertyName("schemaVersion")] int SchemaVersion,
		[property: JsonPropertyName("telemetrySessionId")] string TelemetrySessionId,
		[property: JsonPropertyName("appVersion")] string AppVersion,
		[property: JsonPropertyName("buildChannel")] string BuildChannel,
		[property: JsonPropertyName("timestampUtc")] DateTimeOffset TimestampUtc,
		[property: JsonPropertyName("properties")] IReadOnlyDictionary<string, object?> Properties);
}
