// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Enumerates the Perforce client workspaces on this machine for the entered P4 user, via
/// <c>EpicGames.Perforce</c> using the user's existing credentials (documented host-boundary exception D-PF-1,
/// no plugin-held credentials). Workspace listing failures propagate to the form.
/// Validation reports failures to the caller.
/// </summary>
sealed class P4WorkspaceProvider : IP4WorkspaceProvider
{
	readonly ILogger<P4WorkspaceProvider> _logger;
	readonly Func<string?, string?, Task<IPerforceConnection>> _createConnection;

	public P4WorkspaceProvider(ILogger<P4WorkspaceProvider> logger)
		: this(logger, (port, user) =>
		{
			PerforceSettings settings = new PerforceSettings(PerforceEnvironment.CreateDefaultEnvironment());
			if (!string.IsNullOrWhiteSpace(port))
			{
				settings.ServerAndPort = port;
			}
			if (!string.IsNullOrWhiteSpace(user))
			{
				settings.UserName = user;
			}
			return PerforceConnection.CreateAsync(settings, logger);
		})
	{
	}

	internal P4WorkspaceProvider(ILogger<P4WorkspaceProvider> logger, Func<string?, string?, Task<IPerforceConnection>> createConnection)
	{
		_logger = logger;
		_createConnection = createConnection;
	}

	public async Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
	{
		ct.ThrowIfCancellationRequested();
		try
		{
			using IPerforceConnection connection = await _createConnection(port, user);
			InfoRecord info = await connection.GetInfoAsync(InfoOptions.ShortOutput, ct);
			string? effectiveUser = info.UserName ?? connection.Settings.UserName;

			PerforceResponseList<ClientsRecord> response = await connection.TryGetClientsAsync(ClientsOptions.None, effectiveUser, ct);
			if (!response.Succeeded)
			{
				_logger.LogInformation("Could not list Perforce workspaces: {Error}", response.FirstError);
				throw new InvalidOperationException("Could not list Perforce workspaces.");
			}

			// Only this machine's workspaces (a client with no Host applies anywhere).
			IReadOnlyList<P4Workspace> workspaces = response.Data
				.Where(c => string.IsNullOrEmpty(c.Host) || string.Equals(c.Host, info.ClientHost, StringComparison.OrdinalIgnoreCase))
				.OrderBy(c => c.Name, StringComparer.OrdinalIgnoreCase)
				.Select(c => new P4Workspace(c.Name, c.Root, string.IsNullOrEmpty(c.Stream) ? null : c.Stream, connection.Settings.ServerAndPort, effectiveUser))
				.ToList();
			return new P4WorkspaceList(workspaces, connection.Settings.ServerAndPort, effectiveUser);
		}
		catch (OperationCanceledException)
		{
			throw;
		}
		catch (Exception ex)
		{
			_logger.LogInformation(ex, "Unable to refresh Perforce workspaces.");
			throw;
		}
	}

	public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
		// Native connection creation cannot be cancelled. The core retains ownership until it can dispose the connection.
		=> ValidateWorkspaceCoreAsync(port, user, client, root, targetStream, ct).WaitAsync(ct);

	async Task<P4WorkspaceValidation> ValidateWorkspaceCoreAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
	{
		try
		{
			ct.ThrowIfCancellationRequested();
			using IPerforceConnection connection = await _createConnection(port, user);
			ct.ThrowIfCancellationRequested();
			InfoRecord info = await connection.GetInfoAsync(InfoOptions.ShortOutput, ct);
			string? effectiveUser = info.UserName ?? connection.Settings.UserName;
			List<ClientsRecord> clients = await connection.GetClientsAsync(ClientsOptions.All, effectiveUser, ct);
			StringComparison identityComparison = info.CaseHandling is "insensitive" or "hybrid" ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
			string? message = WorkspaceValidation.ValidateExisting(client, root, clients.Where(workspace => IsLocal(workspace, info.ClientHost))
				.Select(workspace => new P4Workspace(workspace.Name, workspace.Root, workspace.Stream)).ToArray(), identityComparison);
			if (message != null)
			{
				return new P4WorkspaceValidation(message);
			}

			ClientsRecord? existing = clients.FirstOrDefault(workspace => string.Equals(workspace.Name, client, identityComparison));
			if (existing == null)
			{
				List<ClientsRecord> matching = await connection.GetClientsAsync(ClientsOptions.All, client, -1, null, null, ct);
				existing = matching.FirstOrDefault(workspace => string.Equals(workspace.Name, client, identityComparison));
			}
			if (existing == null)
			{
				return new P4WorkspaceValidation(null);
			}
			if (!IsLocal(existing, info.ClientHost) || !string.Equals(existing.Owner, effectiveUser, identityComparison))
			{
				return new P4WorkspaceValidation("This workspace belongs to another user or machine. Choose one of your workspaces on this machine, or use a new workspace name.");
			}
			if (!string.IsNullOrEmpty(existing.ServerId) && !string.Equals(existing.ServerId, info.ServerId, StringComparison.Ordinal))
			{
				return new P4WorkspaceValidation("This workspace is assigned to a different Perforce server. Connect to its server or use a new workspace name.");
			}
			if (!WorkspaceValidation.SamePath(root, existing.Root))
			{
				return new P4WorkspaceValidation("This workspace already has a different root. Use its existing root or choose a new workspace name.");
			}

			P4Workspace workspace = new P4Workspace(existing.Name, existing.Root, existing.Stream, connection.Settings.ServerAndPort, effectiveUser);
			bool hasOpenedFiles = false;
			if (!string.Equals(existing.Stream ?? "", targetStream ?? "", identityComparison))
			{
				hasOpenedFiles = await connection.OpenedAsync(OpenedOptions.AllWorkspaces | OpenedOptions.ShortOutput,
					-1, existing.Name, null, 1, FileSpecList.Any, ct).AnyAsync(ct);
			}
			return new P4WorkspaceValidation(null, workspace, hasOpenedFiles, identityComparison);
		}
		catch (OperationCanceledException)
		{
			throw;
		}
		catch (Exception ex)
		{
			_logger.LogInformation(ex, "Unable to check the local Perforce workspaces.");
			return new P4WorkspaceValidation("Could not verify the workspace. Check the Perforce server, user and sign-in, then check again.");
		}
	}

	static bool IsLocal(ClientsRecord workspace, string? host)
		=> string.IsNullOrEmpty(workspace.Host) || string.Equals(workspace.Host, host, StringComparison.OrdinalIgnoreCase);
}
