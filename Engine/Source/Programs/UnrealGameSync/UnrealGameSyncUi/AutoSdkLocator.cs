// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealGameSync;

namespace UnrealGameSyncUi
{
	/// <summary>
	/// Finds locally synced AutoSDK roots without changing a workspace or downloading SDKs.
	/// </summary>
	static class AutoSdkLocator
	{
		internal sealed record Result(string? Root, string? Notice);

		public static async Task<Result> DiscoverAsync(UserWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			List<DirectoryReference> workspaceRoots = new List<DirectoryReference> { settings.RootDir };
			// These common sibling locations remain discoverable when Perforce is temporarily offline.
			if (settings.RootDir.ParentDirectory is DirectoryReference parent)
			{
				foreach (string name in new[] { "sdk", "SDK", "SDKs", "AutoSDK", "autosdk" })
				{
					workspaceRoots.Add(DirectoryReference.Combine(parent, name));
				}
			}

			string? notice = null;
			try
			{
				using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				timeout.CancelAfter(TimeSpan.FromSeconds(5));
				PerforceSettings perforceSettings = new PerforceSettings(PerforceSettings.Default)
				{
					ClientName = settings.ClientName,
					// The command-line connection supports cancelling an unavailable server during discovery.
					PreferNativeClient = false
				};
				if (!String.IsNullOrEmpty(settings.ServerAndPort)) { perforceSettings.ServerAndPort = settings.ServerAndPort; }
				if (!String.IsNullOrEmpty(settings.UserName)) { perforceSettings.UserName = settings.UserName; }
				using IPerforceConnection perforce = await PerforceConnection.CreateAsync(perforceSettings, logger);
				InfoRecord info = await perforce.GetInfoAsync(InfoOptions.ShortOutput, timeout.Token);
				List<ClientsRecord> clients = await perforce.GetClientsAsync(ClientsOptions.None, info.UserName, timeout.Token);
				foreach (ClientsRecord client in clients)
				{
					if ((String.IsNullOrEmpty(client.Host) || String.Equals(client.Host, info.ClientHost, StringComparison.OrdinalIgnoreCase))
						&& Path.IsPathFullyQualified(client.Root) && Directory.Exists(client.Root))
					{
						workspaceRoots.Add(new DirectoryReference(client.Root));
					}
				}
			}
			catch (Exception ex) when (!cancellationToken.IsCancellationRequested)
			{
				logger.LogWarning(ex, "Unable to query Perforce workspaces for AutoSDK discovery");
				notice = "UGS could not query AutoSDK workspaces. UE_SDKS_ROOT was not set automatically.";
			}

			string hostFolder = OperatingSystem.IsMacOS() ? "HostMac" : OperatingSystem.IsWindows() ? "HostWin64" : "HostLinux";
			List<DirectoryReference> roots = FindRoots(workspaceRoots, hostFolder);
			return roots.Count switch
			{
				1 => new Result(roots[0].FullName, null),
				> 1 => new Result(null, "UGS found multiple AutoSDK roots; set UE_SDKS_ROOT to choose one:\n" + String.Join('\n', roots.Select(x => "  " + x.FullName))),
				_ => new Result(null, notice)
			};
		}

		internal static List<DirectoryReference> FindRoots(IEnumerable<DirectoryReference> workspaceRoots, string hostFolder)
		{
			HashSet<DirectoryReference> results = new HashSet<DirectoryReference>();
			foreach (DirectoryReference workspace in workspaceRoots.Distinct())
			{
				// Support both a stream mapped directly at the root and classic views mapped into AutoSDK/.
				foreach (DirectoryReference candidate in new[] { workspace }.Concat(ChildDirectories(workspace)))
				{
					DirectoryReference host = DirectoryReference.Combine(candidate, hostFolder);
					bool hasSdk = HasSetupScript(host, "setup_env.sh", "setup_env.bat")
						|| ChildDirectories(host).Any(platform => ChildDirectories(platform).Any(version => HasSetupScript(version, "setup.sh", "setup.bat")));
					if (hasSdk)
					{
						// Do not report a symlink to the same SDK as a second choice.
						DirectoryInfo directory = new DirectoryInfo(candidate.FullName);
						results.Add(new DirectoryReference(directory.ResolveLinkTarget(true)?.FullName ?? directory.FullName));
					}
				}
			}
			return results.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase).ToList();
		}

		static bool HasSetupScript(DirectoryReference directory, params string[] names) => names.Any(name => File.Exists(Path.Combine(directory.FullName, name)));

		static IEnumerable<DirectoryReference> ChildDirectories(DirectoryReference directory)
		{
			try
			{
				return Directory.EnumerateDirectories(directory.FullName)
					.Where(x => !Path.GetFileName(x).StartsWith('.')).Select(x => new DirectoryReference(x)).ToArray();
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				return Array.Empty<DirectoryReference>();
			}
		}
	}
}
