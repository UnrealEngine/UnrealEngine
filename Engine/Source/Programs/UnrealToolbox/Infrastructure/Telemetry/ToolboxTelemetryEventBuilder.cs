// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	sealed class ToolboxTelemetryEventBuilder
	{
		readonly Func<DateTimeOffset> _utcNow;

		public string SessionId { get; }
		public string AppVersion { get; }
		public string BuildChannel { get; }

		public ToolboxTelemetryEventBuilder(string sessionId, string appVersion, string buildChannel)
			: this(sessionId, appVersion, buildChannel, () => DateTimeOffset.UtcNow)
		{
		}

		internal ToolboxTelemetryEventBuilder(string sessionId, string appVersion, string buildChannel, Func<DateTimeOffset> utcNow)
		{
			if (!ToolboxTelemetryRedactor.IsSafeIdentifier(sessionId))
			{
				throw new ArgumentException("Telemetry session id must be a normalized identifier.", nameof(sessionId));
			}

			SessionId = sessionId.Trim();
			AppVersion = ToolboxTelemetryRedactor.RedactCommonString(appVersion);
			BuildChannel = ToolboxTelemetryRedactor.RedactCommonString(buildChannel);
			_utcNow = utcNow;
		}

		public ToolboxTelemetryEvent Create(string eventName, IReadOnlyDictionary<string, object?>? properties = null)
		{
			if (!ToolboxTelemetryRedactor.IsSafeEventName(eventName))
			{
				throw new ArgumentException("Telemetry event name must be a stable Toolbox event name.", nameof(eventName));
			}

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);
			return new ToolboxTelemetryEvent(
				eventName,
				ToolboxTelemetrySchema.SchemaVersion,
				SessionId,
				AppVersion,
				BuildChannel,
				_utcNow().ToUniversalTime(),
				redactedProperties);
		}
	}
}
