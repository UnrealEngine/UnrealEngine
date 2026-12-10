// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text;

namespace UnrealToolbox
{
	[SupportedOSPlatform("macos")]
	[StructLayout(LayoutKind.Explicit, Size = 136)]
	internal struct MacProcessInfo
	{
		[field: FieldOffset(12)] internal uint Id { get; }
		[field: FieldOffset(16)] internal uint ParentId { get; }
		[field: FieldOffset(100)] internal uint GroupId { get; }
		[field: FieldOffset(108)] internal uint TerminalDevice { get; }
		[field: FieldOffset(120)] internal ulong StartSeconds { get; }
		[field: FieldOffset(128)] internal ulong StartMicroseconds { get; }

		internal readonly DateTime StartedUtc => DateTime.UnixEpoch.AddSeconds(StartSeconds).AddTicks(checked((long)StartMicroseconds * 10));

		internal static bool TryRead(int id, out MacProcessInfo information)
			=> ReadProcessInfo(id, 3, 0, out information, 136) == 136 && information.Id == id;

		internal static uint UserId => geteuid();

		internal static string? ReadWorkingDirectory(int id)
		{
			// PROC_PIDVNODEPATHINFO has two vnode_info_path records. Each path follows its 152-byte vnode_info.
			byte[] information = new byte[2352];
			if (ReadVnodePaths(id, 9, 0, information, information.Length) != information.Length)
			{
				return null;
			}
			int end = Array.IndexOf(information, (byte)0, 152, 1024);
			string? directory = end > 152 ? Encoding.UTF8.GetString(information, 152, end - 152) : null;
			return directory != null && Path.IsPathFullyQualified(directory) ? directory : null;
		}

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "proc_pidinfo", SetLastError = true)]
		static extern int ReadProcessInfo(int pid, int flavor, ulong argument, out MacProcessInfo information, int size);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "proc_pidinfo", SetLastError = true)]
		static extern int ReadVnodePaths(int pid, int flavor, ulong argument, [Out] byte[] information, int size);

		[DllImport("/usr/lib/libSystem.B.dylib")]
		static extern uint geteuid();
	}
}
