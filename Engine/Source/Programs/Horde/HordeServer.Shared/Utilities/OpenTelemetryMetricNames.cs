// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
