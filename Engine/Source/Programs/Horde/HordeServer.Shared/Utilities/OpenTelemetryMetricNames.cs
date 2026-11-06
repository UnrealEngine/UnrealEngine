// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Utilities
{
	/// <summary>
	/// Names of OpenTelemetry metrics which one project records and another configures
	/// </summary>
	public static class OpenTelemetryMetricNames
	{
		/// <summary>
		/// Counter of completed leases, recorded by the compute plugin. The server raises the number of tag sets it keeps for it.
		/// </summary>
		public const string LeaseComplete = "horde.lease.complete";
	}
}
