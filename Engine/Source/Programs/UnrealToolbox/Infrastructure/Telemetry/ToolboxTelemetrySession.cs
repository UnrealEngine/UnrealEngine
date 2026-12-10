// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	static class ToolboxTelemetrySession
	{
		public static string CreateSessionId()
		{
			return Guid.NewGuid().ToString("N");
		}
	}

	sealed class ToolboxTelemetrySessionState
	{
		readonly string _dataDirectory;
		readonly FileReference _stateFile;
		readonly ILogger _logger;
		bool _sessionActive;

		public string? PreviousTelemetrySessionId { get; private set; }

		public ToolboxTelemetrySessionState(string dataDirectory, ILogger logger)
		{
			_dataDirectory = dataDirectory;
			_stateFile = new FileReference(Path.Combine(dataDirectory, "TelemetrySession.state"));
			_logger = logger;
		}

		public bool? Start(IToolboxTelemetry telemetry)
		{
			if (telemetry is NullToolboxTelemetry)
			{
				return null;
			}

			try
			{
				Directory.CreateDirectory(_dataDirectory);
				byte[]? previousSessionData = FileTransaction.ReadAllBytes(_stateFile);
				string? previousSessionState = previousSessionData == null ? null : Encoding.UTF8.GetString(previousSessionData);
				bool? previousSessionEndedCleanly = previousSessionState == null
					? null
					: String.Equals(previousSessionState, "clean", StringComparison.Ordinal);
				string? previousTelemetrySessionId = previousSessionEndedCleanly == false
					&& Guid.TryParseExact(previousSessionState, "N", out _)
					? previousSessionState
					: null;
				WriteSessionState(telemetry.SessionId);
				PreviousTelemetrySessionId = previousTelemetrySessionId;
				_sessionActive = true;
				return previousSessionEndedCleanly;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException)
			{
				_logger.LogWarning(ex, "Unable to record Toolbox telemetry session state");
				return null;
			}
		}

		public void Complete()
		{
			if (!_sessionActive)
			{
				return;
			}

			try
			{
				WriteSessionState("clean");
				_sessionActive = false;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException)
			{
				_logger.LogWarning(ex, "Unable to clear Toolbox telemetry session state");
			}
		}

		void WriteSessionState(string state)
		{
			using FileTransactionStream stream = FileTransaction.OpenWrite(_stateFile);
			stream.Write(Encoding.UTF8.GetBytes(state));
			stream.CompleteTransaction();
		}
	}
}
