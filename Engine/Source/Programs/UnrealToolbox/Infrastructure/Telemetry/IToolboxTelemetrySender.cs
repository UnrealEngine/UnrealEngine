// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	interface IToolboxTelemetrySender : IDisposable
	{
		Task SendAsync(IReadOnlyList<ToolboxTelemetryEvent> events, CancellationToken cancellationToken);
	}
}
