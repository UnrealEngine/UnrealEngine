// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox
{
	internal static class FileIdentity
	{
		internal static (ulong Volume, UInt128 Index) Read(SafeFileHandle file)
		{
			if (OperatingSystem.IsWindows())
			{
				return WindowsFilePath.ReadFileIdentity(file, "The file identity could not be read.");
			}
			if (!OperatingSystem.IsMacOS())
			{
				throw new PlatformNotSupportedException("File identity is unavailable on this platform.");
			}
			MacFileStatus information;
			int result = RuntimeInformation.ProcessArchitecture == Architecture.X64
				? ReadMacFileStatusInode64(file, out information) : ReadMacFileStatus(file, out information);
			if (result != 0)
			{
				throw new Win32Exception(Marshal.GetLastWin32Error(), "The file identity could not be read.");
			}
			return (information.Device, information.Inode);
		}

		[StructLayout(LayoutKind.Explicit, Size = 144)]
		struct MacFileStatus
		{
			[field: FieldOffset(0)] public uint Device { get; }
			[field: FieldOffset(8)] public ulong Inode { get; }
		}

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "fstat", SetLastError = true)]
		[SupportedOSPlatform("macos")]
		static extern int ReadMacFileStatus(SafeFileHandle file, out MacFileStatus information);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "fstat$INODE64", SetLastError = true)]
		[SupportedOSPlatform("macos")]
		static extern int ReadMacFileStatusInode64(SafeFileHandle file, out MacFileStatus information);
	}
}
