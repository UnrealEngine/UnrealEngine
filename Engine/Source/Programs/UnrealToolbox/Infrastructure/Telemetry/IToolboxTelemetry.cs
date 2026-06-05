// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	interface IToolboxTelemetry
	{
		string SessionId { get; }

		void Record(ToolboxTelemetryEvent telemetryEvent);

		Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken);
	}
}
