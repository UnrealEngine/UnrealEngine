// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>Coordinates a running launcher with host deployment mutations across processes.</summary>
	public static class ToolLaunchLease
	{
		/// <summary>Acquires a shared lease. Keep it until the launched child exits.</summary>
		public static IDisposable AcquireRead(string dataDir, string toolId)
		{
			try
			{
				return Open(dataDir, toolId, FileAccess.Read, FileShare.Read);
			}
			catch (IOException exception) when (IsSharingViolation(exception))
			{
				throw new IOException("The tool is being installed or updated. Retry after the operation finishes.", exception);
			}
		}

		/// <summary>Returns null while a launcher or another host owns the tool.</summary>
		public static IDisposable? TryAcquireMutation(string dataDir, string toolId)
		{
			try
			{
				return Open(dataDir, toolId, FileAccess.ReadWrite, FileShare.None);
			}
			catch (IOException exception) when (IsSharingViolation(exception))
			{
				return null;
			}
		}

		static FileStream Open(string dataDir, string toolId, FileAccess access, FileShare share)
		{
			string directory = ToolLaunchPaths.GetToolDirectory(dataDir, toolId);
			Directory.CreateDirectory(directory);
			return new FileStream(Path.Combine(directory, "launch.lock"), FileMode.OpenOrCreate, access, share);
		}

		static bool IsSharingViolation(IOException exception)
		{
			int error = exception.HResult & 0xffff;
			if (OperatingSystem.IsWindows())
			{
				return error is 32 or 33;
			}
			return OperatingSystem.IsMacOS() ? error == 35 : OperatingSystem.IsLinux() && error == 11;
		}
	}
}
