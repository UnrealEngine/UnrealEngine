// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The single <c>EpicGames.Horde</c> boundary in the plugin (D-LC-7 / D-STM-3). Resolves a tool descriptor to an
/// on-disk tool directory, fetching and extracting it from Horde when it is not already cached under
/// <c>&lt;cache&gt;/&lt;toolId&gt;/&lt;deploymentId&gt;/</c>. Provisioning is <b>atomic</b>: extract into a staging
/// sibling and commit by rename, so an interrupted extract never becomes a false cache hit (REQ-JLC-7). The
/// committed directory's existence is the cache key — present only after a full extract has been committed.
/// </summary>
sealed class HordeToolService : IHordeToolService, IAsyncDisposable
{
	// Sidecar holding the deployment's descriptive version, committed inside the tool dir so it is atomic with the
	// extract and readable on a cache hit (offline) and by the cache listing.
	const string VersionMarker = ".horde-version";

	// Marks a directory as a transient staging area (mid-extract or mid-reclaim) — excluded from the cache listing
	// and never treated as a committed version.
	const string StagingInfix = ".staging-";
	const string DeleteStagingInfix = ".staging-del-";

	readonly IHordeClientProvider _hordeClientProvider;
	readonly IAppDirectories<UnrealOnboardPlugin> _appDirectories;
	readonly ILogger<HordeToolService> _logger;
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213", Justification = "DisposeAsync delegates to StopAsync, which drains and disposes this owned lifetime.")]
	readonly OnboardWorkLifetime _work;

	public HordeToolService(
		IHordeClientProvider hordeClientProvider,
		IAppDirectories<UnrealOnboardPlugin> appDirectories,
		ILogger<HordeToolService> logger)
	{
		_hordeClientProvider = hordeClientProvider;
		_appDirectories = appDirectories;
		_logger = logger;
		_work = new OnboardWorkLifetime(logger);
	}

	public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
		=> _work.RunRetainedAsync(token => ResolveCoreAsync(toolId, pinnedDeploymentId, token), ct);

	async Task<ResolvedTool> ResolveCoreAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
	{
		ValidateCacheDirectoryName(toolId, "tool identifier");
		if (pinnedDeploymentId != null)
		{
			ValidateCacheDirectoryName(pinnedDeploymentId, "deployment identifier");
		}

		DirectoryReference toolRoot;
		try
		{
			toolRoot = DirectoryReference.Combine(_appDirectories.GetCacheDirectory(), toolId);

			// A pinned deployment that is already cached needs no network — the exact version is known, so a pinned deploy
			// is usable offline (REQ-STM-7). Latest cannot short-circuit: learning the newest deployment requires Horde.
			if (pinnedDeploymentId != null)
			{
				DirectoryReference pinnedDir = DirectoryReference.Combine(toolRoot, pinnedDeploymentId);
				if (DirectoryReference.Exists(pinnedDir))
				{
					string version = pinnedDeploymentId;
					try
					{
						version = ReadVersion(pinnedDir) ?? pinnedDeploymentId;
					}
					catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
					{
						_logger.LogWarning(ex, "Unable to read cached Horde tool {ToolId} deployment {DeploymentId} version.", toolId, pinnedDeploymentId);
					}
					return new ResolvedTool(toolId, pinnedDir, pinnedDeploymentId, version);
				}
			}
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			throw new HordeToolException($"Failed to access the Horde tool cache for '{toolId}'.", ex);
		}

		using IHordeClientRef? clientRef = _hordeClientProvider.GetNonInteractiveClientRef();
		IToolDeployment deployment = await GetDeploymentAsync(clientRef, toolId, pinnedDeploymentId, ct);

		DirectoryReference toolDir = DirectoryReference.Combine(toolRoot, deployment.Id.ToString());
		if (!DirectoryReference.Exists(toolDir))
		{
			await ExtractAsync(toolId, deployment, toolRoot, toolDir, ct);
		}
		return new ResolvedTool(toolId, toolDir, deployment.Id.ToString(), deployment.Version);
	}

	public Task CheckAvailabilityAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
		=> _work.RunAsync(async token =>
		{
			ValidateCacheDirectoryName(toolId, "tool identifier");
			if (pinnedDeploymentId != null)
			{
				ValidateCacheDirectoryName(pinnedDeploymentId, "deployment identifier");
				try
				{
					if (DirectoryReference.Exists(DirectoryReference.Combine(_appDirectories.GetCacheDirectory(), toolId, pinnedDeploymentId)))
					{
						return;
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
				{
					throw new HordeToolException("Failed to access the Horde tool cache.", ex);
				}
			}
			using IHordeClientRef? clientRef = _hordeClientProvider.GetNonInteractiveClientRef();
			await GetDeploymentAsync(clientRef, toolId, pinnedDeploymentId, token);
		}, ct);

	static async Task<IToolDeployment> GetDeploymentAsync(IHordeClientRef? clientRef, string toolId, string? pinnedDeploymentId, CancellationToken ct)
	{
		if (clientRef == null)
		{
			throw new HordeToolException(HordeToolFailureKind.Unavailable, "Horde is unavailable. Connect to Horde in Toolbox, then prepare again.");
		}
		try
		{
			IHordeClient client = clientRef.Client;
			// This reference has auth state isolated from attended sign-in. Cached credentials and silent refresh remain available.
			await client.GetAccessTokenAsync(interactive: false, ct);
			ITool? tool = await client.Tools.GetAsync(new ToolId(toolId), ct);
			if (tool == null || tool.Deployments.Count == 0)
			{
				throw new HordeToolException(HordeToolFailureKind.MissingTool, $"Horde tool '{toolId}' has no deployments.");
			}
			if (pinnedDeploymentId != null)
			{
				return tool.Deployments.FirstOrDefault(deployment => deployment.Id.ToString() == pinnedDeploymentId)
					?? throw new HordeToolException(HordeToolFailureKind.MissingTool, $"Horde tool '{toolId}' has no deployment '{pinnedDeploymentId}'.");
			}
			return tool.Deployments[^1];
		}
		catch (Exception ex) when (ex is HttpRequestException or TimeoutException
			|| (ex is OperationCanceledException && !ct.IsCancellationRequested))
		{
			throw CreateProviderFailure(ex, ct);
		}
		catch (Exception ex) when (ex is not (OperationCanceledException or HordeToolException))
		{
			throw new HordeToolException(HordeToolFailureKind.Failure,
				"The Horde tool request failed. Check the connection, then prepare again.", ex);
		}
	}

	static HordeToolException CreateProviderFailure(Exception exception, CancellationToken ct)
	{
		if (ct.IsCancellationRequested && exception is HttpRequestException or OperationCanceledException or TimeoutException)
		{
			throw new OperationCanceledException("The Horde request was cancelled.", exception, ct);
		}
		if (exception is HttpRequestException request)
		{
			return CreateProviderFailure(request);
		}
		return new HordeToolException(HordeToolFailureKind.Unavailable,
			"The Horde request timed out. Check the connection, then prepare again.", exception);
	}

	internal static HordeToolException CreateProviderFailure(HttpRequestException exception)
		=> exception.StatusCode switch
		{
			HttpStatusCode.Unauthorized => new HordeToolException(HordeToolFailureKind.AuthenticationRequired,
				"Horde sign-in is required. Sign in through Toolbox, then prepare again.", exception),
			HttpStatusCode.Forbidden => new HordeToolException(HordeToolFailureKind.AuthorizationDenied,
				"Horde denied access to the tool. Request access to the tool, then prepare again.", exception),
			HttpStatusCode.NotFound => new HordeToolException(HordeToolFailureKind.MissingTool,
				"The Horde tool or deployment was not found.", exception),
			HttpStatusCode.RequestTimeout or HttpStatusCode.TooManyRequests => new HordeToolException(HordeToolFailureKind.Unavailable,
				"Horde timed out or is busy. Try preparing again shortly.", exception),
			null => new HordeToolException(HordeToolFailureKind.Unavailable,
				"Horde could not be reached. Check the connection, then prepare again.", exception),
			HttpStatusCode status when (int)status >= 500 => new HordeToolException(HordeToolFailureKind.Unavailable,
				"Horde could not be reached or returned a service failure. Check the connection, then prepare again.", exception),
			_ => new HordeToolException(HordeToolFailureKind.Failure, "The Horde tool request failed.", exception),
		};

	public Task StopAsync() => _work.StopAsync();

	public ValueTask DisposeAsync() => new ValueTask(StopAsync());

	public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct)
		=> _work.RunAsync(token => Task.Run(() => ScanCache(), token), ct);

	// Scans <cache>/<toolId>/<deploymentId>/ on a background thread (no Horde). Staging dirs are excluded; each
	// version's size is the recursive byte total.
	IReadOnlyList<CachedTool> ScanCache()
	{
		List<CachedTool> cached = new List<CachedTool>();
		try
		{
			DirectoryInfo cacheRoot = _appDirectories.GetCacheDirectory().ToDirectoryInfo();
			if (!cacheRoot.Exists)
			{
				return cached;
			}
			EnumerationOptions options = new EnumerationOptions { IgnoreInaccessible = true };

			foreach (DirectoryInfo toolDir in cacheRoot.EnumerateDirectories("*", options))
			{
				string toolId = toolDir.Name;
				try
				{
					foreach (DirectoryInfo versionDir in toolDir.EnumerateDirectories("*", options))
					{
						if (versionDir.Name.Contains(DeleteStagingInfix, StringComparison.Ordinal))
						{
							try
							{
								Directory.Delete(versionDir.FullName, recursive: true);
							}
							catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
							{
								_logger.LogWarning(ex, "Unable to reclaim abandoned Horde tool staging directory {DirectoryName} for {ToolId}.", versionDir.Name, toolId);
							}
							continue;
						}
						if (versionDir.Name.Contains(StagingInfix, StringComparison.Ordinal))
						{
							continue;
						}
						try
						{
							string deploymentId = versionDir.Name;
							string version = ReadVersionFile(versionDir.FullName) ?? deploymentId;
							cached.Add(new CachedTool(toolId, deploymentId, version, DirectorySize(versionDir)));
						}
						catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
						{
							_logger.LogWarning(ex, "Skipping unreadable cached Horde tool {ToolId} deployment {DeploymentId}.", toolId, versionDir.Name);
						}
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to scan cached Horde tool {ToolId}.", toolId);
				}
			}
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			_logger.LogWarning(ex, "Unable to scan Horde tool cache.");
		}
		return cached;
	}

	public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => _work.RunAsync(token => Task.Run(() =>
	{
		ValidateCacheDirectoryName(toolId, "tool identifier");
		ValidateCacheDirectoryName(deploymentId, "deployment identifier");
		try
		{
			DirectoryReference toolRoot = DirectoryReference.Combine(_appDirectories.GetCacheDirectory(), toolId);
			DirectoryReference toolDir = DirectoryReference.Combine(toolRoot, deploymentId);
			if (!DirectoryReference.Exists(toolDir))
			{
				return;   // already gone — nothing to reclaim
			}

			// Atomic reclaim: move the version aside to a staging sibling, then delete. A concurrent resolve never sees a
			// half-deleted directory it would treat as a valid cache (REQ-STM-NF-4), and an interrupted delete leaves only
			// a staging dir a later cache scan can reclaim.
			DirectoryReference graveyard = DirectoryReference.Combine(toolRoot, $"{deploymentId}{DeleteStagingInfix}{Guid.NewGuid():N}");
			Directory.Move(toolDir.FullName, graveyard.FullName);
			try
			{
				Directory.Delete(graveyard.FullName, recursive: true);
			}
			catch (IOException)
			{
			}
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or AppDirectoryException)
		{
			throw new HordeToolException($"Failed to reclaim cached Horde tool '{toolId}' deployment '{deploymentId}'.", ex);
		}
	}, token), ct);

	static void ValidateCacheDirectoryName(string value, string label)
	{
		if (string.IsNullOrWhiteSpace(value)
			|| value is "." or ".."
			|| (value.Length >= 2 && value[1] == ':')
			|| value.Contains('/', StringComparison.Ordinal)
			|| value.Contains('\\', StringComparison.Ordinal)
			|| value.EndsWith(".", StringComparison.Ordinal)
			|| value.EndsWith(" ", StringComparison.Ordinal)
			|| value.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
		{
			throw new HordeToolException($"The Horde {label} is invalid.");
		}
	}

	// The descriptive version is persisted inside the committed tool dir, so a pinned cache hit can report it without
	// contacting Horde (and the Tools tab can list it). Absent (an older cache) → caller falls back to the id.
	static string? ReadVersion(DirectoryReference toolDir) => ReadVersionFile(toolDir.FullName);

	static string? ReadVersionFile(string directoryFullName)
	{
		string marker = Path.Combine(directoryFullName, VersionMarker);
		return File.Exists(marker) ? File.ReadAllText(marker).Trim() : null;
	}

	// Recursive on-disk size; an unreadable file/dir is skipped rather than failing the whole scan.
	static long DirectorySize(DirectoryInfo dir)
	{
		long total = 0;
		try
		{
			foreach (FileInfo file in dir.EnumerateFiles("*", SearchOption.AllDirectories))
			{
				try
				{
					total += file.Length;
				}
				catch (IOException)
				{
				}
			}
		}
		catch (IOException) { }
		catch (UnauthorizedAccessException) { }
		return total;
	}

	// Extract into a staging dir and commit by moving it into place — an interrupted extract never leaves a
	// half-populated dir that a later run would treat as cached (REQ-JLC-7).
	internal async Task ExtractAsync(string toolId, IToolDeployment deployment, DirectoryReference toolRoot, DirectoryReference toolDir, CancellationToken ct)
	{
		_logger.LogInformation("Provisioning {Tool} {Version} from Horde…", toolId, deployment.Version);
		DirectoryReference.CreateDirectory(toolRoot);
		DirectoryReference stagingDir = DirectoryReference.Combine(toolRoot, $"{deployment.Id}{StagingInfix}{Guid.NewGuid():N}");
		try
		{
			DirectoryReference.CreateDirectory(stagingDir);
			await deployment.Content.ExtractAsync(stagingDir.ToDirectoryInfo(), new ExtractOptions(), _logger, ct);
			// Stamp the version inside staging so it commits atomically with the dir (REQ-JLC-7).
			await FileReference.WriteAllTextAsync(FileReference.Combine(stagingDir, VersionMarker), deployment.Version, ct);
			if (!Directory.Exists(toolDir.FullName))
			{
				Directory.Move(stagingDir.FullName, toolDir.FullName);
			}
		}
		catch (Exception ex) when (ex is HttpRequestException or TimeoutException
			|| (ex is OperationCanceledException && !ct.IsCancellationRequested))
		{
			throw CreateProviderFailure(ex, ct);
		}
		catch (Exception ex) when (ex is not (OperationCanceledException or HordeToolException))
		{
			throw new HordeToolException($"Failed to provision Horde tool '{toolId}' ({deployment.Version}).", ex);
		}
		finally
		{
			if (Directory.Exists(stagingDir.FullName))
			{
				try
				{
					Directory.Delete(stagingDir.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to clean up Horde tool staging directory for {ToolId}.", toolId);
				}
			}
		}
	}
}
