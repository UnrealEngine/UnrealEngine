// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

using System.Threading.Tasks;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealGameSync;

namespace UnrealGameSyncCmd.Utils
{
	public static class PerforceConnectionUtils
	{
		public static Task<IPerforceConnection> ConnectAsync(string? serverAndPort, string? userName, string? clientName, ILoggerFactory loggerFactory)
		{
			PerforceSettings settings = new PerforceSettings(PerforceSettings.Default);
			settings.ClientName = clientName;
			// UGS_P4_NATIVE=0 runs commands through p4.exe instead of the native client library, as the GUI's "Use native Perforce
			// library" option does
			settings.PreferNativeClient = Environment.GetEnvironmentVariable("UGS_P4_NATIVE") != "0";
			if (!String.IsNullOrEmpty(serverAndPort))
			{
				settings.ServerAndPort = serverAndPort;
			}
			if (!String.IsNullOrEmpty(userName))
			{
				settings.UserName = userName;
			}

			return PerforceConnection.CreateAsync(settings, loggerFactory.CreateLogger("Perforce"));
		}

		public static Task<IPerforceConnection> ConnectAsync(UserWorkspaceSettings settings, ILoggerFactory loggerFactory)
		{
			return ConnectAsync(settings.ServerAndPort, settings.UserName, settings.ClientName, loggerFactory);
		}

		/// <summary>
		/// Creates a connection for the workspace that only connects when it runs its first command (for workspaces in Lore mode)
		/// </summary>
		public static IPerforceConnection CreateLazy(UserWorkspaceSettings settings, ILoggerFactory loggerFactory)
		{
			PerforceSettings perforceSettings = new PerforceSettings(PerforceSettings.Default);
			perforceSettings.ClientName = settings.ClientName;
			perforceSettings.PreferNativeClient = Environment.GetEnvironmentVariable("UGS_P4_NATIVE") != "0";
			if (!String.IsNullOrEmpty(settings.ServerAndPort))
			{
				perforceSettings.ServerAndPort = settings.ServerAndPort;
			}
			if (!String.IsNullOrEmpty(settings.UserName))
			{
				perforceSettings.UserName = settings.UserName;
			}
			return new UnrealGameSync.Lore.LazyPerforceConnection(perforceSettings, loggerFactory.CreateLogger("Perforce"));
		}
	}
}
