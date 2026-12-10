// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealGameSync;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Utils
{
	internal static class WorkspaceLockUtils
	{
		/// <summary>
		/// Takes the workspace's lock (the one syncs take, in the GUI and the CLI) for a command that changes the workspace, or fails if
		/// another process has it. Released when disposed. Null where workspace locks aren't supported.
		/// </summary>
		public static async Task<WorkspaceLock?> AcquireAsync(DirectoryReference rootDir)
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				return null;
			}
			WorkspaceLock workspaceLock = new WorkspaceLock(rootDir);
			if (!await workspaceLock.TryAcquireAsync())
			{
				workspaceLock.Dispose();
				throw new UserErrorException("Another process (a sync in UGS or 'ugs') is using this workspace; try again once it's done.");
			}
			return workspaceLock;
		}
	}
}
