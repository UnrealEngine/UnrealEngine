// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.ServiceProcess;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace LoreDriver.Execution;

/// <summary>
/// Virtual filesystem a Lore workspace is materialized through
/// </summary>
public enum LoreVfsMode
{
	/// <summary>
	/// Files are written to disk by the Lore CLI (the default)
	/// </summary>
	None,

	/// <summary>
	/// Epic's Split Write File System: reads are served on demand from Lore's shared store and
	/// writes go to a separate backing directory. Windows x64 only; needs the EpicVFS kernel
	/// driver and a running Lore service.
	/// </summary>
	Swfs,
}

/// <summary>
/// Why a Lore workspace was materialized through the mode it was
/// </summary>
public enum LoreVfsReason
{
	/// <summary>
	/// The workspace method did not ask for a virtual filesystem
	/// </summary>
	NotRequested,

	/// <summary>
	/// SWFS was asked for and every precondition held
	/// </summary>
	Enabled,

	/// <summary>
	/// The vfs value in the workspace method is not one this driver supports
	/// </summary>
	UnknownValue,

	/// <summary>
	/// The agent machine opted out through <see cref="LoreVfsPreflight.OptOutEnvVar"/>
	/// </summary>
	DisabledOnAgent,

	/// <summary>
	/// SWFS exists only on x64 Windows
	/// </summary>
	UnsupportedPlatform,

	/// <summary>
	/// The EpicVFS kernel driver is not installed on this machine
	/// </summary>
	DriverNotInstalled,

	/// <summary>
	/// The EpicVFS kernel driver is installed but not running. A mount without it hangs rather than failing.
	/// </summary>
	DriverNotRunning,

	/// <summary>
	/// No Lore service is running for this account
	/// </summary>
	ServiceNotRunning,

	/// <summary>
	/// The Lore service did not answer a status query in time
	/// </summary>
	ServiceUnresponsive,

	/// <summary>
	/// The Lore service status query failed or returned output this driver could not read
	/// </summary>
	ServiceStatusUnreadable,

	/// <summary>
	/// The Lore service reported no usable path to its own executable
	/// </summary>
	ServiceBinaryMissing,

	/// <summary>
	/// The EpicVFS driver already holds its maximum number of mounts
	/// </summary>
	MountLimitReached,

	/// <summary>
	/// The previous SWFS instance of this workspace could not be released
	/// </summary>
	TeardownFailed,

	/// <summary>
	/// The SWFS clone itself failed
	/// </summary>
	CloneFailed,

	/// <summary>
	/// The preflight threw; the exception is in the log
	/// </summary>
	PreflightFailed,

	/// <summary>
	/// Logging in through the Lore service failed
	/// </summary>
	LoginFailed,

	/// <summary>
	/// The workspace has view entries. This Lore version does not guarantee an SWFS mount filters by the
	/// view, so tools that enumerate the tree could build a different set of files than a files-on-disk
	/// agent on the same workspace type.
	/// </summary>
	ViewNotSupported,

	/// <summary>
	/// The Lore service runs a different Lore build than the driver's staged binary. The service protocol
	/// has no handshake, so the two must match exactly.
	/// </summary>
	VersionMismatch,
}

/// <summary>
/// State of the EpicVFS kernel driver
/// </summary>
public enum EpicVfsDriverState
{
	/// <summary>
	/// Not installed
	/// </summary>
	NotInstalled,

	/// <summary>
	/// Installed but not running
	/// </summary>
	Stopped,

	/// <summary>
	/// Running
	/// </summary>
	Running,
}

/// <summary>
/// A message the Lore service buffered for <c>lore service status</c>, such as an SWFS read it
/// could not complete
/// </summary>
/// <param name="Level">Lore log level name (error, warn, info, ...)</param>
/// <param name="Message">Message text</param>
public sealed record LoreServiceMessage(string Level, string Message)
{
	/// <summary>
	/// Whether the message reports a problem
	/// </summary>
	public bool IsProblem => Level.Equals("error", StringComparison.OrdinalIgnoreCase) || Level.Equals("warn", StringComparison.OrdinalIgnoreCase);
}

/// <summary>
/// What <c>lore service status --json</c> reported
/// </summary>
/// <param name="Running">Whether a service is running for this account</param>
/// <param name="BinaryPath">Path of the running service's executable</param>
/// <param name="UptimeMs">Milliseconds since the service started</param>
/// <param name="MountCount">SWFS mounts the service holds</param>
/// <param name="Messages">Messages the service had buffered; reading status drains them</param>
public sealed record LoreServiceStatus(bool Running, string? BinaryPath, long UptimeMs, int MountCount, IReadOnlyList<LoreServiceMessage> Messages);

/// <summary>
/// Result of running the status query
/// </summary>
/// <param name="Status">Parsed status, or null if the output held none</param>
/// <param name="ExitCode">Exit code of the CLI</param>
/// <param name="TimedOut">Whether the query was abandoned at its timeout</param>
/// <param name="Error">Why the CLI could not be run at all, when it could not</param>
public sealed record LoreServiceStatusResult(LoreServiceStatus? Status, int ExitCode, bool TimedOut, string? Error = null);

/// <summary>
/// Which virtual filesystem a Lore workspace is materialized through, and why
/// </summary>
/// <param name="RequestedValue">The raw vfs value from the workspace method, or null when absent</param>
/// <param name="Requested">The mode the workspace method asked for</param>
/// <param name="Effective">The mode the workspace is materialized through</param>
/// <param name="Reason">Why <paramref name="Effective"/> is what it is</param>
/// <param name="Detail">Extra context for the reason, such as an exit code</param>
/// <param name="ServiceBinaryPath">Executable of the running Lore service; every SWFS command runs it so client and service versions match</param>
/// <param name="MountCount">SWFS mounts the Lore service held when the decision was made</param>
public sealed record LoreVfsDecision(string? RequestedValue, LoreVfsMode Requested, LoreVfsMode Effective, LoreVfsReason Reason, string? Detail = null, string? ServiceBinaryPath = null, int? MountCount = null)
{
	/// <summary>
	/// Decision for a workspace that did not ask for a virtual filesystem
	/// </summary>
	public static LoreVfsDecision NotRequested { get; } = new LoreVfsDecision(null, LoreVfsMode.None, LoreVfsMode.None, LoreVfsReason.NotRequested);

	/// <summary>
	/// Whether the workspace asked for a virtual filesystem and is not getting one
	/// </summary>
	public bool IsFallback => Requested != Effective;

	/// <summary>
	/// Whether this outcome is normal for a correctly set up machine, so it belongs at Information
	/// level rather than Warning. A machine that was never set up for SWFS (no driver, or not
	/// Windows) is expected in a mixed pool; one that was set up and is not working is not.
	/// </summary>
	public bool IsExpected => Reason is LoreVfsReason.NotRequested or LoreVfsReason.Enabled or LoreVfsReason.DisabledOnAgent or LoreVfsReason.UnsupportedPlatform or LoreVfsReason.DriverNotInstalled or LoreVfsReason.ViewNotSupported;

	/// <summary>
	/// Whether the preflight reached the platform, driver and service checks, so its outcome already
	/// says whether the Lore service can be used and a second query would learn nothing new
	/// </summary>
	public bool ServiceWasChecked => Requested == LoreVfsMode.Swfs && Reason is not (LoreVfsReason.UnknownValue or LoreVfsReason.DisabledOnAgent or LoreVfsReason.PreflightFailed or LoreVfsReason.ViewNotSupported);

	/// <summary>
	/// Returns this decision changed to a plain-disk fallback for the given reason
	/// </summary>
	public LoreVfsDecision FallBack(LoreVfsReason reason, string? detail)
		=> this with { Effective = LoreVfsMode.None, Reason = reason, Detail = detail };

	/// <summary>
	/// What an operator can do about this outcome, or null when there is nothing to do
	/// </summary>
	public string? Remediation => Reason switch
	{
		LoreVfsReason.UnknownValue => "Set vfs=swfs or vfs=none in the workspace type's method.",
		LoreVfsReason.DisabledOnAgent => $"Unset {LoreVfsPreflight.OptOutEnvVar} on this agent to allow SWFS.",
		LoreVfsReason.DriverNotRunning => "Start the driver from an elevated session: sc start epicvfs",
		LoreVfsReason.ServiceNotRunning => "Start the Lore service ('lore service run') under the agent's account, from an install outside the agent's working directory, with the same TMP/TEMP (and LORE_SERVICE_SOCKET, if set) the agent has: the service's socket lives in that temp directory. The driver never starts it: a service started inside a lease is killed when the lease ends.",
		LoreVfsReason.ServiceUnresponsive => "Check 'lore service status' on the agent; a service that cannot reach the EpicVFS driver blocks instead of failing.",
		LoreVfsReason.ServiceStatusUnreadable => "Run 'lore service status' on the agent. The service must run the same Lore version as the driver's staged binary; a different version can fail this query.",
		LoreVfsReason.ServiceBinaryMissing => "Restart the Lore service from a stable install location.",
		LoreVfsReason.MountLimitReached => $"Release unused SWFS instances with 'lore --repository <dir> repository instance delete'; the driver holds at most {LoreVfsPreflight.MountLimit} mounts per machine.",
		LoreVfsReason.TeardownFailed => "Release the instance by hand with 'lore --repository <dir> repository instance delete', run from outside that directory with the Lore service running. If 'lore repository instance list' no longer shows it, the directory holds no mount and can be deleted.",
		LoreVfsReason.CloneFailed => "See the clone output above and 'lore service status' on the agent.",
		LoreVfsReason.PreflightFailed => "See the exception above.",
		LoreVfsReason.ViewNotSupported => "Use a workspace type without view entries for SWFS, until Lore confirms SWFS mounts apply views.",
		LoreVfsReason.VersionMismatch => "Install the Lore service from the same Lore build as the driver's staged binary (see the two versions above).",
		LoreVfsReason.LoginFailed => "See the login output above; the service authenticates with the same API key as the driver. The service's Lore must be 0.12 or later, which reads the token from LORE_TOKEN (SWFS itself needs 0.13).",
		_ => null,
	};
}

/// <summary>
/// Machine facts the SWFS preflight reads. Separate from <see cref="LoreVfsPreflight"/> so tests can supply them.
/// </summary>
public interface ILoreVfsHost
{
	/// <summary>
	/// Whether this is x64 Windows, the only platform SWFS exists on
	/// </summary>
	bool IsWindowsX64 { get; }

	/// <summary>
	/// Reads an environment variable of the driver process
	/// </summary>
	string? GetEnvironmentVariable(string name);

	/// <summary>
	/// Whether a file exists
	/// </summary>
	bool FileExists(string path);

	/// <summary>
	/// Reads the state of the EpicVFS kernel driver
	/// </summary>
	EpicVfsDriverState GetDriverState();

	/// <summary>
	/// Runs <c>lore service status --json</c>
	/// </summary>
	Task<LoreServiceStatusResult> GetServiceStatusAsync(string loreExecutable, TimeSpan timeout, CancellationToken cancellationToken);

	/// <summary>
	/// Runs <c>lore --version</c>; null when it cannot be read
	/// </summary>
	Task<string?> GetVersionAsync(string loreExecutable, TimeSpan timeout, CancellationToken cancellationToken);
}

/// <summary>
/// Decides whether a Lore workspace can be materialized through SWFS on this machine
/// </summary>
public sealed class LoreVfsPreflight
{
	/// <summary>
	/// Key of the workspace method parameter that requests a virtual filesystem
	/// </summary>
	public const string MethodKey = "vfs";

	/// <summary>
	/// Agent environment variable that, set to 0/false/no/off, keeps SWFS off on that machine
	/// whatever the workspace asks for
	/// </summary>
	public const string OptOutEnvVar = "UE_HORDE_LORE_VFS";

	/// <summary>
	/// Mounts the EpicVFS driver holds machine-wide
	/// </summary>
	public const int MountLimit = 8;

	/// <summary>
	/// Service name of the EpicVFS kernel driver
	/// </summary>
	public const string DriverServiceName = "epicvfs";

	/// <summary>
	/// How long a status query may take before the service counts as unresponsive
	/// </summary>
	public static readonly TimeSpan StatusTimeout = TimeSpan.FromSeconds(60);

	readonly ILoreVfsHost _host;

	/// <summary>
	/// Constructor
	/// </summary>
	public LoreVfsPreflight(ILoreVfsHost host)
	{
		_host = host;
	}

	/// <summary>
	/// Parses the vfs value of a workspace method
	/// </summary>
	/// <param name="value">Raw value, or null when absent</param>
	/// <param name="mode">The mode it names; <see cref="LoreVfsMode.None"/> when it names none this driver supports</param>
	/// <returns>False when the value is present and unsupported</returns>
	public static bool TryParseMode(string? value, out LoreVfsMode mode)
	{
		mode = LoreVfsMode.None;
		if (String.IsNullOrWhiteSpace(value) || value.Trim().Equals("none", StringComparison.OrdinalIgnoreCase))
		{
			return true;
		}
		if (value.Trim().Equals("swfs", StringComparison.OrdinalIgnoreCase))
		{
			mode = LoreVfsMode.Swfs;
			return true;
		}
		// Deliberately not "default": Lore resolves it to FUSE on Linux and to a plain clone on
		// macOS, so it would not mean SWFS on most of a mixed pool.
		return false;
	}

	/// <summary>
	/// Decides the mode for a workspace that asked for <paramref name="requestedValue"/>
	/// </summary>
	/// <param name="requestedValue">Raw vfs value from the workspace method</param>
	/// <param name="stagedLoreExecutable">The driver's staged Lore CLI, used to query the service</param>
	/// <param name="logger">Logger for the facts the decision was based on</param>
	/// <param name="cancellationToken">Cancellation token</param>
	public async Task<LoreVfsDecision> EvaluateAsync(string? requestedValue, string stagedLoreExecutable, ILogger logger, CancellationToken cancellationToken)
	{
		if (!TryParseMode(requestedValue, out LoreVfsMode requested))
		{
			return new LoreVfsDecision(requestedValue, LoreVfsMode.None, LoreVfsMode.None, LoreVfsReason.UnknownValue, $"'{requestedValue}' is not a supported vfs value");
		}
		if (requested == LoreVfsMode.None)
		{
			return LoreVfsDecision.NotRequested with { RequestedValue = requestedValue };
		}

		LoreVfsDecision decision = new LoreVfsDecision(requestedValue, requested, requested, LoreVfsReason.Enabled);

		string? optOut = _host.GetEnvironmentVariable(OptOutEnvVar);
		if (IsOff(optOut))
		{
			return decision.FallBack(LoreVfsReason.DisabledOnAgent, $"{OptOutEnvVar}={optOut}");
		}

		return await EvaluateServiceAsync(decision, stagedLoreExecutable, logger, cancellationToken);
	}

	/// <summary>
	/// Checks the platform, the EpicVFS driver and the Lore service, without reading the workspace
	/// method or the agent opt-out. Used on its own to release an SWFS instance a workspace no longer
	/// asks for, which needs the service whatever the workspace now wants.
	/// </summary>
	public async Task<LoreVfsDecision> EvaluateServiceAsync(LoreVfsDecision decision, string stagedLoreExecutable, ILogger logger, CancellationToken cancellationToken)
	{
		if (!_host.IsWindowsX64)
		{
			return decision.FallBack(LoreVfsReason.UnsupportedPlatform, $"{RuntimeInformation.OSDescription} {RuntimeInformation.OSArchitecture}");
		}

		EpicVfsDriverState driverState = _host.GetDriverState();
		logger.LogInformation("EpicVFS driver: {DriverState}", driverState);
		if (driverState == EpicVfsDriverState.NotInstalled)
		{
			return decision.FallBack(LoreVfsReason.DriverNotInstalled, null);
		}
		if (driverState != EpicVfsDriverState.Running)
		{
			return decision.FallBack(LoreVfsReason.DriverNotRunning, null);
		}

		LoreServiceStatusResult result = await _host.GetServiceStatusAsync(stagedLoreExecutable, StatusTimeout, cancellationToken);
		if (result.TimedOut)
		{
			return decision.FallBack(LoreVfsReason.ServiceUnresponsive, $"no answer within {StatusTimeout.TotalSeconds:0}s");
		}
		if (result.Status == null)
		{
			return decision.FallBack(LoreVfsReason.ServiceStatusUnreadable, result.Error ?? $"exit code {result.ExitCode}");
		}

		LoreServiceStatus status = result.Status;
		LogServiceMessages(status.Messages, logger);
		if (!status.Running)
		{
			return decision.FallBack(LoreVfsReason.ServiceNotRunning, null);
		}

		logger.LogInformation("Lore service: running for {Uptime}, executable {BinaryPath}, {MountCount} SWFS mount(s)",
			TimeSpan.FromMilliseconds(status.UptimeMs), status.BinaryPath, status.MountCount);

		if (String.IsNullOrEmpty(status.BinaryPath) || !_host.FileExists(status.BinaryPath))
		{
			return decision.FallBack(LoreVfsReason.ServiceBinaryMissing, status.BinaryPath);
		}

		// The service protocol carries no handshake, so a client and service of different builds can
		// misread each other. Every SWFS command runs the service's own binary; this makes sure that
		// binary is also the build the driver was tested with.
		string? serviceVersion = await _host.GetVersionAsync(status.BinaryPath, StatusTimeout, cancellationToken);
		string? stagedVersion = await _host.GetVersionAsync(stagedLoreExecutable, StatusTimeout, cancellationToken);
		logger.LogInformation("Lore versions: service {ServiceVersion}, driver {StagedVersion}", serviceVersion ?? "unknown", stagedVersion ?? "unknown");
		if (serviceVersion == null || stagedVersion == null || !String.Equals(serviceVersion, stagedVersion, StringComparison.Ordinal))
		{
			return decision.FallBack(LoreVfsReason.VersionMismatch, $"service '{serviceVersion ?? "unknown"}', driver '{stagedVersion ?? "unknown"}'");
		}

		return decision with { ServiceBinaryPath = status.BinaryPath, MountCount = status.MountCount };
	}

	/// <summary>
	/// Reads the Lore service status for its buffered messages and copies them into the job log
	/// </summary>
	/// <param name="loreExecutable">CLI to query with; the service's own executable once known</param>
	/// <param name="logger">Job logger</param>
	/// <param name="cancellationToken">Cancellation token</param>
	public async Task DrainServiceMessagesAsync(string loreExecutable, ILogger logger, CancellationToken cancellationToken)
	{
		LoreServiceStatusResult result = await _host.GetServiceStatusAsync(loreExecutable, StatusTimeout, cancellationToken);
		if (result.Status != null)
		{
			LogServiceMessages(result.Status.Messages, logger);
		}
		else
		{
			logger.LogInformation("Could not read Lore service messages ({Outcome})", result.TimedOut ? "timed out" : $"exit code {result.ExitCode}");
		}
	}

	/// <summary>
	/// Copies messages the Lore service buffered into the job log. Reading status drains them,
	/// so this is the only place they surface.
	/// </summary>
	public static void LogServiceMessages(IReadOnlyList<LoreServiceMessage> messages, ILogger logger)
	{
		foreach (LoreServiceMessage message in messages)
		{
			if (message.IsProblem)
			{
				logger.LogWarning("Lore service: [{Level}] {Message}", message.Level, message.Message);
			}
			else
			{
				logger.LogInformation("Lore service: [{Level}] {Message}", message.Level, message.Message);
			}
		}
	}

	/// <summary>
	/// Parses the newline-delimited JSON events of <c>lore service status --json</c>
	/// </summary>
	/// <returns>The status, or null if no status event was found. Lines that are not JSON events are skipped.</returns>
	public static LoreServiceStatus? ParseServiceStatus(IEnumerable<string> lines)
	{
		LoreServiceStatus? status = null;
		List<LoreServiceMessage> messages = new List<LoreServiceMessage>();
		foreach (string line in lines)
		{
			string trimmed = line.Trim();
			if (!trimmed.StartsWith('{'))
			{
				continue;
			}
			try
			{
				using JsonDocument document = JsonDocument.Parse(trimmed);
				JsonElement root = document.RootElement;
				if (!root.TryGetProperty("tagName", out JsonElement tagName) || !root.TryGetProperty("data", out JsonElement data))
				{
					continue;
				}
				switch (tagName.GetString())
				{
					case "serviceStatus":
						status = new LoreServiceStatus(
							Running: GetInt64(data, "running") != 0,
							BinaryPath: data.TryGetProperty("binaryPath", out JsonElement binaryPath) ? binaryPath.GetString() : null,
							UptimeMs: GetInt64(data, "uptimeMs"),
							MountCount: (int)GetInt64(data, "swfsMountCount"),
							Messages: messages);
						break;
					case "serviceMessage":
						messages.Add(new LoreServiceMessage(
							data.TryGetProperty("level", out JsonElement level) ? level.ToString() : "unknown",
							data.TryGetProperty("message", out JsonElement message) ? message.GetString() ?? String.Empty : String.Empty));
						break;
				}
			}
			catch (JsonException)
			{
				// Not an event; the CLI may interleave plain text
			}
			catch (InvalidOperationException)
			{
				// An event whose fields have unexpected types
			}
		}
		return status;
	}

	static long GetInt64(JsonElement data, string name)
		=> data.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.Number && value.TryGetInt64(out long result) ? result : 0;

	/// <summary>
	/// Whether an environment value means off, matching how Lore reads its own switches
	/// </summary>
	public static bool IsOff(string? value)
		=> value != null && value.Trim().ToUpperInvariant() is "0" or "FALSE" or "NO" or "OFF";
}

/// <summary>
/// Reads the machine facts the SWFS preflight needs from the real system
/// </summary>
public sealed class LoreVfsHost : ILoreVfsHost
{
	/// <inheritdoc/>
	public bool IsWindowsX64 => OperatingSystem.IsWindows() && RuntimeInformation.OSArchitecture == Architecture.X64;

	/// <inheritdoc/>
	public string? GetEnvironmentVariable(string name) => Environment.GetEnvironmentVariable(name);

	/// <inheritdoc/>
	public bool FileExists(string path) => File.Exists(path);

	/// <inheritdoc/>
	public EpicVfsDriverState GetDriverState()
	{
		if (!OperatingSystem.IsWindows())
		{
			return EpicVfsDriverState.NotInstalled;
		}
		return GetWindowsDriverState();
	}

	[SupportedOSPlatform("windows")]
	static EpicVfsDriverState GetWindowsDriverState()
	{
		// ServiceController rather than parsing 'sc query', whose output is localized
		EpicVfsDriverState state = EpicVfsDriverState.NotInstalled;
		foreach (ServiceController device in ServiceController.GetDevices())
		{
			using (device)
			{
				if (state == EpicVfsDriverState.NotInstalled && device.ServiceName.Equals(LoreVfsPreflight.DriverServiceName, StringComparison.OrdinalIgnoreCase))
				{
					state = (device.Status == ServiceControllerStatus.Running) ? EpicVfsDriverState.Running : EpicVfsDriverState.Stopped;
				}
			}
		}
		return state;
	}

	/// <inheritdoc/>
	public async Task<string?> GetVersionAsync(string loreExecutable, TimeSpan timeout, CancellationToken cancellationToken)
	{
		using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		timeoutSource.CancelAfter(timeout);
		try
		{
			StringBuilder output = new StringBuilder();
			using ManagedProcessGroup processGroup = new ManagedProcessGroup();
			using ManagedProcess process = new ManagedProcess(processGroup, loreExecutable, "--version", null, null, ProcessPriorityClass.Normal);
			await process.CopyToAsync((buffer, offset, length) => output.Append(Encoding.UTF8.GetString(buffer, offset, length)), 4096, timeoutSource.Token);
			await process.WaitForExitAsync(timeoutSource.Token);
			string version = output.ToString().Trim();
			return (process.ExitCode == 0 && version.Length > 0) ? version : null;
		}
		catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
		{
			return null;
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			return null;
		}
	}

	/// <inheritdoc/>
	public async Task<LoreServiceStatusResult> GetServiceStatusAsync(string loreExecutable, TimeSpan timeout, CancellationToken cancellationToken)
	{
		using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		timeoutSource.CancelAfter(timeout);

		List<string> lines = new List<string>();
		StringBuilder pending = new StringBuilder();
		try
		{
			// Disposing the process kills the query if it is abandoned at the timeout
			using ManagedProcessGroup processGroup = new ManagedProcessGroup();
			using ManagedProcess process = new ManagedProcess(processGroup, loreExecutable, "service status --json --non-interactive --no-pager", null, null, ProcessPriorityClass.Normal);
			await process.CopyToAsync((buffer, offset, length) =>
			{
				pending.Append(Encoding.UTF8.GetString(buffer, offset, length));
				string text = pending.ToString();
				int newline;
				while ((newline = text.IndexOf('\n', StringComparison.Ordinal)) >= 0)
				{
					lines.Add(text[..newline]);
					text = text[(newline + 1)..];
				}
				pending.Clear().Append(text);
			}, 4096, timeoutSource.Token);
			await process.WaitForExitAsync(timeoutSource.Token);
			if (pending.Length > 0)
			{
				lines.Add(pending.ToString());
			}
			return new LoreServiceStatusResult(LoreVfsPreflight.ParseServiceStatus(lines), process.ExitCode, false);
		}
		catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
		{
			return new LoreServiceStatusResult(null, -1, true);
		}
		catch (Exception ex) when (ex is not OperationCanceledException)
		{
			// The CLI could not be started at all
			return new LoreServiceStatusResult(null, -1, false, $"could not run {loreExecutable}: {ex.Message}");
		}
	}
}
