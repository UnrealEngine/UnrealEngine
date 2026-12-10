// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Google.Protobuf;
using Google.Protobuf.WellKnownTypes;
using HordeCommon.Rpc.Tasks;

namespace HordeServer.Agents.Leases
{
	/// <summary>
	/// Helpers for the kind of a lease. The kind is the full protobuf message name of the lease payload (for example "ExecuteJobTask"),
	/// so new task types get a kind without any registration. Leases created before the kind was recorded have no kind.
	/// </summary>
	public static class LeaseKinds
	{
		/// <summary>
		/// Kind of a job batch lease
		/// </summary>
		public static string ExecuteJob { get; } = ExecuteJobTask.Descriptor.FullName;

		/// <summary>
		/// Kind of a compute lease
		/// </summary>
		public static string Compute { get; } = ComputeTask.Descriptor.FullName;

		/// <summary>
		/// Kind of a workspace conform lease
		/// </summary>
		public static string Conform { get; } = ConformTask.Descriptor.FullName;

		/// <summary>
		/// Kind of an agent upgrade lease
		/// </summary>
		public static string Upgrade { get; } = UpgradeTask.Descriptor.FullName;

		/// <summary>
		/// Kind of an agent shutdown lease
		/// </summary>
		public static string Shutdown { get; } = ShutdownTask.Descriptor.FullName;

		/// <summary>
		/// Kind of an agent restart lease
		/// </summary>
		public static string Restart { get; } = RestartTask.Descriptor.FullName;

		/// <summary>
		/// Determines the kind of a lease from its payload (a packed <see cref="Any"/>)
		/// </summary>
		/// <param name="payload">Payload of the lease</param>
		/// <returns>The full message name of the payload, or null if the payload cannot be parsed or has no type</returns>
		public static string? FromPayload(ReadOnlySpan<byte> payload)
		{
			Any any;
			try
			{
				any = Any.Parser.ParseFrom(payload);
			}
			catch (InvalidProtocolBufferException)
			{
				return null;
			}

			if (any.TypeUrl.Length == 0)
			{
				return null;
			}

			// The type name is whatever follows the last slash. Null if there is none (a malformed url).
			int idx = any.TypeUrl.LastIndexOf('/');
			string name = (idx == -1) ? String.Empty : any.TypeUrl.Substring(idx + 1);
			return (name.Length == 0) ? null : name;
		}
	}
}
