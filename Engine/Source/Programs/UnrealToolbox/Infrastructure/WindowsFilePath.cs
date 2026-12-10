// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox
{
	internal static class WindowsFilePath
	{
		internal static (ulong Volume, UInt128 Index) ReadFileIdentity(SafeFileHandle file, string failureMessage)
		{
			if (!OperatingSystem.IsWindows())
			{
				throw new PlatformNotSupportedException("Windows file identity is unavailable on this platform.");
			}
			if (!GetFileInformationByHandleEx(file, 18, out FileIdInformation information, (uint)Marshal.SizeOf<FileIdInformation>()))
			{
				throw new IOException(failureMessage, new Win32Exception(Marshal.GetLastWin32Error()));
			}
			return (information.VolumeSerialNumber, ((UInt128)information.FileIdHigh << 64) | information.FileIdLow);
		}

		// FILE_ID_INFO preserves the full file identity on ReFS as well as NTFS.
		[StructLayout(LayoutKind.Sequential)]
		readonly struct FileIdInformation
		{
			public readonly ulong VolumeSerialNumber;
			public readonly ulong FileIdLow;
			public readonly ulong FileIdHigh;
		}

		[DllImport("kernel32.dll", ExactSpelling = true, SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GetFileInformationByHandleEx(SafeFileHandle file, int informationClass, out FileIdInformation information, uint size);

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
