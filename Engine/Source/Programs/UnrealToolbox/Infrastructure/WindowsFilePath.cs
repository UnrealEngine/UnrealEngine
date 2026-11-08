// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox
{
	internal static class WindowsFilePath
	{
		internal static string ReadFinalPath(SafeFileHandle file, string failureMessage)
		{
			if (!OperatingSystem.IsWindows())
			{
				throw new PlatformNotSupportedException("Final file path resolution is Windows-only.");
			}
			char[] buffer = new char[32768];
			uint length = GetFinalPathNameByHandleW(file, buffer, (uint)buffer.Length, 0);
			if (length == 0 || length >= buffer.Length)
			{
				throw new IOException(failureMessage, new Win32Exception(Marshal.GetLastWin32Error()));
			}
			string path = new string(buffer, 0, (int)length);
			// Callers use ordinary DOS or UNC syntax.
			if (path.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase))
			{
				path = @"\\" + path[8..];
			}
			else if (path.Length >= 7 && path.StartsWith(@"\\?\", StringComparison.Ordinal) && path[5] == ':' && path[6] == '\\')
			{
				path = path[4..];
			}
			return path;
		}

		[DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
		static extern uint GetFinalPathNameByHandleW(SafeFileHandle file, [Out] char[] path, uint length, uint flags);
	}
}
