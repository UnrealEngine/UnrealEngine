// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;

namespace UnrealBuildTool
{
	/// <summary>State of a cloud helper as the provider reports it.</summary>
	enum UbaCloudHelperState
	{
		/// <summary>Requested, no address yet.</summary>
		Pending,
		/// <summary>Has an address; its agent may still be starting.</summary>
		Running,
		/// <summary>Stopping or gone.</summary>
		Terminated,
	}

	/// <summary>One helper machine (a spot VM, or a local agent for the loopback provider).</summary>
	sealed class UbaCloudHelper
	{
		/// <summary>Provider id (instance id, process id).</summary>
		public required string Id { get; init; }

		/// <summary>Cores the helper offers (vCPUs).</summary>
		public int Cores { get; set; }

		/// <summary>Address the host connects to, once known.</summary>
		public string? Address { get; set; }

		/// <summary>Port the helper's agent listens on.</summary>
		public int Port { get; set; }

		/// <summary>Current state.</summary>
		public UbaCloudHelperState State { get; set; } = UbaCloudHelperState.Pending;

		/// <summary>When the provider accepted the request.</summary>
		public DateTime LaunchedUtc { get; init; } = DateTime.UtcNow;

		/// <summary>When the helper stopped (for the cost estimate).</summary>
		public DateTime? EndedUtc { get; set; }

		/// <summary>When the helper's uba-cloud:expires tag says it must be gone (orphan sweep).</summary>
		public DateTime? ExpiresUtc { get; set; }

		/// <summary>True once the host's AddClient call succeeded.</summary>
		public bool Connected { get; set; }

		/// <summary>Number of AddClient attempts so far.</summary>
		public int ConnectAttempts { get; set; }

		/// <summary>Instance type or a description, for the summary.</summary>
		public string Kind { get; set; } = String.Empty;

		/// <inheritdoc/>
		public override string ToString() => $"{Id} ({Kind}, {Cores} cores, {State}{(Address != null ? $", {Address}:{Port}" : "")})";
	}

	/// <summary>
	/// A cloud (or loopback) source of UBA helpers for <see cref="UBAAgentCoordinatorCloud"/>. Providers create
	/// only tagged resources of one install and session, so the orphan sweep and teardown can find everything they made.
	/// </summary>
	interface IUbaCloudProvider : IAsyncDisposable
	{
		/// <summary>Short name for logs (Aws, Gcp, Loopback).</summary>
		string Name { get; }

		/// <summary>Check credentials and the account (refuse root credentials); false with a reason when the provider cannot run.</summary>
		Task<(bool Ok, string Reason)> InitAsync(CancellationToken cancellationToken);

		/// <summary>Remove helpers that an earlier session left behind (expired tags); returns how many were terminated.</summary>
		Task<int> SweepOrphansAsync(CancellationToken cancellationToken);

		/// <summary>Ask for up to `count` helpers whose agents listen with the session's crypto key; returns what was accepted.</summary>
		Task<IReadOnlyList<UbaCloudHelper>> LaunchAsync(int count, UbaCloudSecret sessionCrypto, CancellationToken cancellationToken);

		/// <summary>Refresh state and addresses of the given helpers.</summary>
		Task RefreshAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken);

		/// <summary>Terminate the given helpers (best effort, idempotent).</summary>
		Task TerminateAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken);
	}
}
