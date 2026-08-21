// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Enumerates the Perforce client workspaces on this machine for the ambient P4 user, via
/// <c>EpicGames.Perforce</c> against the user's environment (a documented exception to the host-boundary rule,
/// D-PF-1; no plugin-held credentials). Best-effort: any failure (no server, not signed in, no env) yields an
/// empty list rather than throwing into the UI.
/// </summary>
sealed class P4WorkspaceProvider : IP4WorkspaceProvider
{
	readonly ILogger<P4WorkspaceProvider> _logger;

	public P4WorkspaceProvider(ILogger<P4WorkspaceProvider> logger) => _logger = logger;

	public async Task<IReadOnlyList<P4Workspace>> GetWorkspacesAsync(CancellationToken ct)
	{
		ct.ThrowIfCancellationRequested();
		try
		{
			using IPerforceConnection connection = await PerforceConnection.CreateAsync(_logger);
			InfoRecord info = await connection.GetInfoAsync(InfoOptions.ShortOutput, ct);
			string? user = info.UserName ?? connection.Settings.UserName;

			PerforceResponseList<ClientsRecord> response = await connection.TryGetClientsAsync(ClientsOptions.None, user, ct);
			if (!response.Succeeded)
			{
				_logger.LogInformation("Could not list Perforce workspaces: {Error}", response.FirstError);
				return Array.Empty<P4Workspace>();
			}

			// Only this machine's workspaces (a client with no Host applies anywhere).
			return response.Data
				.Where(c => string.IsNullOrEmpty(c.Host) || string.Equals(c.Host, info.ClientHost, StringComparison.OrdinalIgnoreCase))
				.OrderBy(c => c.Name, StringComparer.OrdinalIgnoreCase)
				.Select(c => new P4Workspace(c.Name, c.Root, string.IsNullOrEmpty(c.Stream) ? null : c.Stream))
				.ToList();
		}
		catch (OperationCanceledException)
		{
			throw;
		}
		catch (Exception ex)
		{
			_logger.LogInformation(ex, "Perforce is unavailable; listing no workspaces.");
			return Array.Empty<P4Workspace>();
		}
	}
}
