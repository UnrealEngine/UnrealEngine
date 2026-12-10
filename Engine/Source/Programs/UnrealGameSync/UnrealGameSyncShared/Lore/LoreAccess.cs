// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// Where a workspace's file content comes from
	/// </summary>
	public enum WorkspaceBackend
	{
		/// <summary>
		/// Files are synced from Perforce (the default)
		/// </summary>
		Perforce,

		/// <summary>
		/// Files are synced from a Lore mirror of the stream, with no Perforce commands on the sync path. Lore is the only record of what
		/// the workspace has; Perforce's have table stays as it was at takeover and is updated only for the files being submitted.
		/// </summary>
		Lore,
	}

	/// <summary>
	/// Lore settings for a workspace whose backend is <see cref="WorkspaceBackend.Lore"/>
	/// </summary>
	public class LoreWorkspaceSettings
	{
		/// <summary>
		/// Repository URL of the mirror (see <see cref="LoreWorkspace.GetConfiguredRemote"/>); empty until the workspace is switched to Lore mode
		/// </summary>
		public string Remote { get; set; } = String.Empty;

		/// <summary>
		/// Lore branch mirroring the workspace's stream
		/// </summary>
		public string Branch { get; set; } = "main";

		/// <summary>
		/// Shared store to use, or null for the default (see LoreSync.GetSharedStoreDir)
		/// </summary>
		public string? SharedStore { get; set; }

		/// <summary>
		/// Perforce stream the branch mirrors (eg. //Depot/Main): the workspace's stream while it is in Lore mode. The Perforce
		/// client's own stream is only changed when a submit needs it.
		/// </summary>
		public string? Stream { get; set; }

		/// <summary>
		/// Whether the Perforce client leaves synced files writable (allwrite). Recorded at takeover so syncs follow the same read-only
		/// convention as Perforce without asking it, and the workspace can go back to Perforce.
		/// </summary>
		public bool AllWrite { get; set; }

		/// <summary>
		/// Changelist the workspace was synced to when Lore took it over: what Perforce's have table still describes
		/// </summary>
		public int TakeoverChange { get; set; }

		/// <summary>
		/// Lore revision the workspace was taken over at (the revision mirroring <see cref="TakeoverChange"/>)
		/// </summary>
		public string? TakeoverRevision { get; set; }

		/// <summary>
		/// Stream the Perforce client is on, as of the takeover (a Lore stream switch doesn't change the client). While it differs from
		/// <see cref="Stream"/>, a checkout in P4V opens the client stream's file while the disk has the other stream's content.
		/// </summary>
		public string? ClientStream { get; set; }

		/// <summary>
		/// Hours between full workspace checks run by syncs when a check is slow (large workspaces: about a minute for five million files), or
		/// 0 for none on a timer. Quick checks run on every sync either way, and full checks also run whenever a sync finds files Perforce
		/// changed outside UGS.
		/// </summary>
		public int FullCheckIntervalHours { get; set; }

		/// <summary>
		/// Whether the workspace's files come from another stream than the Perforce client's (after a Lore stream switch)
		/// </summary>
		[System.Text.Json.Serialization.JsonIgnore]
		public bool IsOnOtherStreamThanClient => ClientStream != null && Stream != null && !String.Equals(ClientStream, Stream, StringComparison.OrdinalIgnoreCase);
	}

	/// <summary>
	/// Outcome of checking access to a Lore repository
	/// </summary>
	public enum LoreAccessState
	{
		/// <summary>
		/// The repository is reachable with the current login
		/// </summary>
		Ok,

		/// <summary>
		/// There is no valid login for the server
		/// </summary>
		NotAuthenticated,

		/// <summary>
		/// The server refused access with the current login (an expired login, or no permission for the repository)
		/// </summary>
		NotAuthorized,

		/// <summary>
		/// The repository doesn't exist, or the user isn't allowed to see it
		/// </summary>
		NotFound,

		/// <summary>
		/// Anything else (network, server, client errors)
		/// </summary>
		Error,
	}

	/// <summary>
	/// Result of <see cref="LoreAccess.CheckAsync"/>
	/// </summary>
	/// <param name="State">Outcome</param>
	/// <param name="Message">Explanation for the user, including what to do</param>
	/// <param name="RepositoryId">Repository id when the repository is reachable</param>
	public record class LoreAccessResult(LoreAccessState State, string Message, string? RepositoryId);

	/// <summary>
	/// Checks and establishes access to a Lore repository
	/// </summary>
	public static class LoreAccess
	{
		/// <summary>
		/// Lore error code for "Not authorized to access repository"
		/// </summary>
		public const int NotAuthorizedErrorCode = 17;

		/// <summary>
		/// Lore error code for "Not found"
		/// </summary>
		public const int NotFoundErrorCode = 79;

		/// <summary>
		/// Gets the server part of a repository URL ("lores://host/repo", "host/repo")
		/// </summary>
		public static string GetHost(string remote)
		{
			string withoutScheme = StripScheme(remote);
			int slash = withoutScheme.IndexOf('/', StringComparison.Ordinal);
			return (slash >= 0) ? withoutScheme.Substring(0, slash) : withoutScheme;
		}

		/// <summary>
		/// Gets the repository URL with an explicit scheme
		/// </summary>
		public static string GetRepositoryAddress(string remote) => remote.Contains("://", StringComparison.Ordinal) ? remote : "lores://" + remote;

		static string StripScheme(string remote)
		{
			int scheme = remote.IndexOf("://", StringComparison.Ordinal);
			return (scheme >= 0) ? remote.Substring(scheme + 3) : remote;
		}

		/// <summary>
		/// Checks whether the repository can be reached with the current login
		/// </summary>
		public static async Task<LoreAccessResult> CheckAsync(LoreCli cli, string remote, CancellationToken cancellationToken)
		{
			string url = GetRepositoryAddress(remote);
			try
			{
				string repositoryId = await cli.GetRepositoryIdAsync(url, cancellationToken);
				return new LoreAccessResult(LoreAccessState.Ok, $"Lore repository {url} is reachable.", repositoryId);
			}
			catch (LoreException ex)
			{
				return Classify(ex, remote);
			}
		}

		/// <summary>
		/// Whether a command failed for want of a valid login (none, or an expired one), which logging in again may fix
		/// </summary>
		public static bool IsLoginFailure(LoreException ex) => ex.IsNotAuthenticated || ex.ErrorCode == NotAuthorizedErrorCode;

		/// <summary>
		/// Explains a failed command if the cause is the login or permissions, or returns null for other failures
		/// </summary>
		public static string? DescribeFailure(LoreException ex, string remote)
		{
			LoreAccessResult result = Classify(ex, remote);
			return (result.State == LoreAccessState.Error) ? null : result.Message;
		}

		static LoreAccessResult Classify(LoreException ex, string remote)
		{
			string url = GetRepositoryAddress(remote);
			if (ex.IsNotAuthenticated)
			{
				return new LoreAccessResult(LoreAccessState.NotAuthenticated, $"Not logged in to Lore server {GetHost(remote)}. Log in with 'lore login {GetHost(remote)}' (or 'ugs lore-login'), which opens a browser to sign in.", null);
			}
			if (ex.ErrorCode == NotAuthorizedErrorCode)
			{
				return new LoreAccessResult(LoreAccessState.NotAuthorized, $"Lore server {GetHost(remote)} refused access to {url}. Your login may have expired (log in again with 'lore login {GetHost(remote)}' or 'ugs lore-login'), or you may need to be granted access to it.", null);
			}
			if (ex.ErrorCode == NotFoundErrorCode)
			{
				return new LoreAccessResult(LoreAccessState.NotFound, $"Lore repository {url} was not found. If it should exist, you probably need to be granted access to it.", null);
			}
			return new LoreAccessResult(LoreAccessState.Error, $"Unable to reach Lore repository {url}: {ex.Message}", null);
		}

		/// <summary>
		/// Runs the interactive Lore login for the repository's server (opens a browser), forwarding Lore's messages (eg. the sign-in URL)
		/// to the logger. Returns whether the login succeeded.
		/// </summary>
		public static async Task<bool> LoginAsync(LoreCli cli, string remote, ILogger logger, CancellationToken cancellationToken)
		{
			// Plain text output: the login prints the sign-in URL for the user
			LoreCli interactive = new LoreCli(cli.Executable, null, logger) { GlobalArguments = Array.Empty<string>() };
			LoreCommandResult result = await interactive.RunAsync(new[] { "login", GetHost(remote) }, null, cancellationToken, line => logger.LogInformation("lore: {Line}", line));
			if (!result.Succeeded)
			{
				logger.LogError("Lore login failed: {Message}", result.ErrorMessage);
			}
			return result.Succeeded;
		}
	}
}
