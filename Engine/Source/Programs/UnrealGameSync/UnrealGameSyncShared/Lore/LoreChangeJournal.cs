// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using EpicGames.Core;
using Microsoft.Win32.SafeHandles;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// A point in a volume's change journal: the journal's identity, and an update sequence number in it
	/// </summary>
	/// <param name="JournalId">Identity of the journal (a recreated journal has another one)</param>
	/// <param name="Usn">Update sequence number</param>
	public readonly record struct LoreJournalPosition(ulong JournalId, long Usn);

	/// <summary>
	/// Reads the NTFS change journal (the USN journal) of a workspace's volume. Windows records every change to every file on the volume in
	/// it, so the files changed between two points come straight from it, whoever changed them (P4V's Get Latest, a revert, 'p4 clean', an
	/// editor), without walking the workspace. The unprivileged read needs no admin rights (Windows 10 1709 and later). The journal is a ring
	/// of a fixed size (32 MB to 1 GB on the volumes measured, hours to days of changes), and not every volume has one: a point the journal
	/// no longer holds, a journal recreated since, or a volume without one all mean the changes are unknown, and the caller checks more.
	/// </summary>
	public static class LoreChangeJournal
	{
		const uint FsctlQueryUsnJournal = 0x000900F4;
		const uint FsctlReadUnprivilegedUsnJournal = 0x000903AB;
		const uint FileReadAttributes = 0x80;
		const uint FileShareAll = 7;
		const uint OpenExisting = 3;
		const uint FileFlagBackupSemantics = 0x02000000;
		const uint FileAttributeDirectory = 0x10;
		const uint FileAttributeReadOnly = 0x1;

		[StructLayout(LayoutKind.Sequential)]
		struct FileId128
		{
			public ulong Low;
			public ulong High;
		}

		[StructLayout(LayoutKind.Sequential)]
		struct FileIdDescriptor
		{
			public uint Size;
			public int Type;
			public FileId128 Id;
		}

		[DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode, EntryPoint = "CreateFileW")]
		static extern SafeFileHandle CreateFile(string fileName, uint desiredAccess, uint shareMode, IntPtr securityAttributes, uint creationDisposition, uint flagsAndAttributes, IntPtr templateFile);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern bool DeviceIoControl(SafeFileHandle device, uint ioControlCode, byte[]? inBuffer, int inBufferSize, byte[] outBuffer, int outBufferSize, out int bytesReturned, IntPtr overlapped);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern SafeFileHandle OpenFileById(SafeFileHandle volumeHint, ref FileIdDescriptor fileId, uint desiredAccess, uint shareMode, IntPtr securityAttributes, uint flagsAndAttributes);

		[DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode, EntryPoint = "GetFinalPathNameByHandleW")]
		static extern uint GetFinalPathNameByHandle(SafeFileHandle file, [Out] char[] filePath, uint filePathLength, uint flags);

		static SafeFileHandle? OpenDirectory(DirectoryReference dir)
		{
			if (!OperatingSystem.IsWindows())
			{
				return null;
			}
			SafeFileHandle handle = CreateFile(dir.FullName, FileReadAttributes, FileShareAll, IntPtr.Zero, OpenExisting, FileFlagBackupSemantics, IntPtr.Zero);
			if (handle.IsInvalid)
			{
				handle.Dispose();
				return null;
			}
			return handle;
		}

		/// <summary>
		/// The journal's identity, first and next update sequence numbers, or null if the volume has no journal (or it can't be read)
		/// </summary>
		static (ulong JournalId, long FirstUsn, long NextUsn)? Query(SafeFileHandle handle)
		{
			byte[] data = new byte[80];
			if (!DeviceIoControl(handle, FsctlQueryUsnJournal, null, 0, data, data.Length, out int returned, IntPtr.Zero) || returned < 24)
			{
				return null;
			}
			return (BitConverter.ToUInt64(data, 0), BitConverter.ToInt64(data, 8), BitConverter.ToInt64(data, 16));
		}

		/// <summary>
		/// The current end of the change journal of the volume holding a folder, or null if the volume has none (or it can't be read)
		/// </summary>
		public static LoreJournalPosition? GetPosition(DirectoryReference dir)
		{
			try
			{
				using SafeFileHandle? handle = OpenDirectory(dir);
				if (handle == null)
				{
					return null;
				}
				(ulong JournalId, long FirstUsn, long NextUsn)? journal = Query(handle);
				return (journal == null) ? null : new LoreJournalPosition(journal.Value.JournalId, journal.Value.NextUsn);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or EntryPointNotFoundException or DllNotFoundException)
			{
				return null;
			}
		}

		/// <summary>
		/// The files under a folder changed (created, written, renamed, deleted, or attributes changed) between two points of its volume's
		/// change journal, as paths relative to the folder with forward slashes. Null if the changes can't be known: the journal no longer
		/// holds the first point, or was recreated since, or the volume has none.
		/// </summary>
		/// <param name="root">Folder whose files to report</param>
		/// <param name="from">Point the changes are counted from</param>
		/// <param name="to">Point they're counted to (eg. the start of a sync, so its own writes don't count)</param>
		/// <param name="readOnlyOnly">Only files whose last change left them read-only (as Perforce leaves the files it writes), so files
		/// that are writable, like build outputs, aren't even looked up</param>
		public static HashSet<string>? FindChanged(DirectoryReference root, LoreJournalPosition from, LoreJournalPosition to, bool readOnlyOnly = false)
		{
			try
			{
				using SafeFileHandle? handle = OpenDirectory(root);
				if (handle == null)
				{
					return null;
				}
				(ulong JournalId, long FirstUsn, long NextUsn)? journal = Query(handle);
				if (journal == null || journal.Value.JournalId != from.JournalId || to.JournalId != from.JournalId || from.Usn < journal.Value.FirstUsn)
				{
					return null;
				}
				string? rootPath = GetPath(handle);
				if (rootPath == null)
				{
					return null;
				}
				string rootPrefix = rootPath.TrimEnd('\\') + "\\";

				// The unprivileged read leaves file names out: records give the file's id and its folder's. Folders are looked up once each, and
				// files only under the root; files deleted since can't be looked up (Lore's own record then has them as missing).
				Dictionary<(ulong, ulong), bool> folderInRoot = new Dictionary<(ulong, ulong), bool>();
				Dictionary<(ulong, ulong, ushort), uint> files = new Dictionary<(ulong, ulong, ushort), uint>();
				byte[] request = new byte[48];
				byte[] buffer = new byte[1 << 20];
				long start = from.Usn;
				bool done = false;
				while (!done && start < to.Usn)
				{
					BitConverter.GetBytes(start).CopyTo(request, 0);
					BitConverter.GetBytes(0xFFFFFFFFu).CopyTo(request, 8);
					BitConverter.GetBytes(from.JournalId).CopyTo(request, 32);
					BitConverter.GetBytes((ushort)2).CopyTo(request, 40);
					BitConverter.GetBytes((ushort)3).CopyTo(request, 42);
					if (!DeviceIoControl(handle, FsctlReadUnprivilegedUsnJournal, request, request.Length, buffer, buffer.Length, out int returned, IntPtr.Zero))
					{
						return null;
					}
					if (returned <= 8)
					{
						break;
					}
					for (int offset = 8; offset < returned;)
					{
						int length = BitConverter.ToInt32(buffer, offset);
						if (length <= 0)
						{
							break;
						}
						ushort major = BitConverter.ToUInt16(buffer, offset + 4);
						(ulong, ulong) file, parent;
						long usn;
						uint attributes;
						if (major == 2)
						{
							file = (BitConverter.ToUInt64(buffer, offset + 8), 0);
							parent = (BitConverter.ToUInt64(buffer, offset + 16), 0);
							usn = BitConverter.ToInt64(buffer, offset + 24);
							attributes = BitConverter.ToUInt32(buffer, offset + 52);
						}
						else
						{
							file = (BitConverter.ToUInt64(buffer, offset + 8), BitConverter.ToUInt64(buffer, offset + 16));
							parent = (BitConverter.ToUInt64(buffer, offset + 24), BitConverter.ToUInt64(buffer, offset + 32));
							usn = BitConverter.ToInt64(buffer, offset + 40);
							attributes = BitConverter.ToUInt32(buffer, offset + 68);
						}
						if (usn >= to.Usn)
						{
							done = true;
							break;
						}
						if ((attributes & FileAttributeDirectory) == 0)
						{
							if (!folderInRoot.TryGetValue(parent, out bool inRoot))
							{
								string? folder = GetPathById(handle, parent, major);
								inRoot = folder != null && (folder + "\\").StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase);
								folderInRoot[parent] = inRoot;
							}
							if (inRoot)
							{
								files[(file.Item1, file.Item2, major)] = attributes;
							}
						}
						offset += length;
					}
					start = BitConverter.ToInt64(buffer, 0);
				}

				HashSet<string> changed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				foreach (((ulong low, ulong high, ushort major), uint attributes) in files)
				{
					if (readOnlyOnly && (attributes & FileAttributeReadOnly) == 0)
					{
						continue;
					}
					string? path = GetPathById(handle, (low, high), major);
					if (path != null && path.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase))
					{
						changed.Add(path.Substring(rootPrefix.Length).Replace('\\', '/'));
					}
				}
				return changed;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or EntryPointNotFoundException or DllNotFoundException or ArgumentException)
			{
				return null;
			}
		}

		static string? GetPathById(SafeFileHandle volumeHint, (ulong Low, ulong High) id, ushort major)
		{
			FileIdDescriptor descriptor = new FileIdDescriptor { Size = (uint)Marshal.SizeOf<FileIdDescriptor>(), Type = (major == 2) ? 0 : 2, Id = new FileId128 { Low = id.Low, High = id.High } };
			using SafeFileHandle file = OpenFileById(volumeHint, ref descriptor, FileReadAttributes, FileShareAll, IntPtr.Zero, FileFlagBackupSemantics);
			return file.IsInvalid ? null : GetPath(file);
		}

		static string? GetPath(SafeFileHandle handle)
		{
			char[] path = new char[1024];
			uint length = GetFinalPathNameByHandle(handle, path, (uint)path.Length, 0);
			if (length == 0 || length >= path.Length)
			{
				return null;
			}
			string result = new string(path, 0, (int)length);
			return result.StartsWith(@"\\?\UNC\", StringComparison.Ordinal) ? @"\\" + result.Substring(8) : result.StartsWith(@"\\?\", StringComparison.Ordinal) ? result.Substring(4) : result;
		}
	}
}
