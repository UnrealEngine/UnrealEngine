// Copyright Epic Games, Inc. All Rights Reserved.
#nullable enable

using System;
using System.IO;
using System.Threading;

namespace AutomationTool
{
	/// <summary>
	/// Common interface for device file clients (Android via UAFT protocol, iOS via AFC).
	/// DirList must always return size+attributes format:
	///   Each entry is one line starting with 'd' (dir) or 'f' (file), space, then
	///   optional "perms size name" or "size name" or just "name".
	/// </summary>
	public interface IDeviceFileClient
	{
		// ─── Directory operations ─────────────────────────────────────────────

		/// <summary>List directory in size+attributes format. Returns null if not accessible.</summary>
		string? DirList(string Path);

		/// <summary>Recursive flat listing: directory lines end with ':', file lines are names only.</summary>
		string? DirListFlat(string Path);

		/// <summary>List directory with explicit option flags. Options is a string of single-char flags:
		/// R = recurse, S = include filesize, A = include POSIX permissions, T = include mtime_ms (v104+).</summary>
		string? DirList(string Path, string Options);

		/// <summary>Flat recursive listing with explicit option flags (same flags as DirList).</summary>
		string? DirListFlat(string Path, string Options);

		bool DirExists(string Path);
		bool DirCreate(string Path, out string? Error);
		bool DirDelete(string Path, out string? Error);
		bool DirDeleteRecurse(string Path, out string? Error);

		// ─── File operations ──────────────────────────────────────────────────

		bool FileExists(string Path);
		bool FileDelete(string Path, out string? Error);
		bool FileMove(string From, string To, out string? Error);
		bool FileCopy(string From, string To, out string? Error);

		/// <summary>Pull file from device to local path.</summary>
		bool FileRead(string Src, string Dst);

		/// <summary>Pull file from device to stream; OnSizeKnown called with total bytes when known.</summary>
		bool FileRead(string Src, Stream Dst,
			IProgress<TransferProgress>? Progress,
			CancellationToken Ct,
			Action<long>? OnSizeKnown = null,
			Action<long>? OnMTimeKnown = null);

		/// <summary>Push local file to device.</summary>
		bool FileWrite(string Src, string Dst);

		/// <summary>Push stream to device.</summary>
		bool FileWrite(Stream Src, long Size, string Dst);

		/// <summary>Set the modification time on a device file. Returns false on servers that don't
		/// support it (pre-v104 wire protocol, or AFC which has no setter). Wire format mirrors
		/// Command_FileWriteHandshake: server reads 8 bytes of mtime_ms LE then path string.</summary>
		bool SetMTime(string Path, long MTimeMs);

		// ─── Performance ──────────────────────────────────────────────────────

		double SpeedTestMbps(string Label = "USB", int TimedRuns = 3);
		double SpeedTestSingleRunMbps(string Label = "USB", int TestMB = 4);

		// ─── Identity ────────────────────────────────────────────────────────

		string GetDevice();
	}
}
