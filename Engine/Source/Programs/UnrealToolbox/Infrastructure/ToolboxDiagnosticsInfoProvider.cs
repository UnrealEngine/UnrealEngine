// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	sealed class ToolboxDiagnosticsInfoProvider
	{
		readonly IToolboxTelemetry _telemetry;
		readonly ToolboxTelemetryEventBuilder _telemetryEventBuilder;

		public ToolboxDiagnosticsInfoProvider(IToolboxTelemetry telemetry, ToolboxTelemetryEventBuilder telemetryEventBuilder)
		{
			_telemetry = telemetry;
			_telemetryEventBuilder = telemetryEventBuilder;
		}

		public string TelemetrySessionId => _telemetry.SessionId;
		public string AppVersion => _telemetryEventBuilder.AppVersion;
		public string BuildChannel => _telemetryEventBuilder.BuildChannel;
		public static string SettingsAndDataDirectory => Program.DataDir.FullName;
		public static string LogPath => Program.LogFile.FullName;

		public string GetCopyText()
		{
			return String.Join(Environment.NewLine,
				$"TelemetrySessionId: {TelemetrySessionId}",
				$"AppVersion: {AppVersion}",
				$"BuildChannel: {BuildChannel}",
				$"SettingsAndDataDirectory: {SettingsAndDataDirectory}",
				$"LogPath: {LogPath}");
		}
	}
}
