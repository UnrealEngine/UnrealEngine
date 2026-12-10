// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;

namespace UnrealGameSync.P4X;

/// <summary>
/// Finds whether a workspace is a virtual workspace of p4x (https://github.ol.epicgames.net/danny-couture/p4tools), whose files
/// the p4x service shows through a mount. The service tells which workspaces it mounted in its virtual drive manifest
/// (protocol 1, docs/virtual-drives.md of FilePeak); the store of the service lists every virtual workspace, mounted or not,
/// in clones.txt.
/// </summary>
public static class P4XWorkspace
{
	/// <summary>
	/// The name of the program, looked for in the PATH when the service's own can't be found
	/// </summary>
	const string ExecutableName = "p4x.exe";

	/// <summary>
	/// The registry key under HKEY_CURRENT_USER that 'p4x set' stores settings in
	/// </summary>
	const string SettingsKey = @"Software\p4x";

	/// <summary>
	/// How far the start time of a process may be from the one the manifest has, for rounding between the two
	/// </summary>
	static readonly TimeSpan s_startTimeTolerance = TimeSpan.FromSeconds(1);

	/// <summary>
	/// Finds whether the workspace at the given root is a p4x virtual workspace
	/// </summary>
	/// <param name="localRoot">The root of the workspace UGS syncs (the local folder of its stream)</param>
	/// <param name="clientName">The Perforce client of the workspace</param>
	/// <param name="logger">Logger for what is found</param>
	/// <returns>What is known of the virtual workspace, or null when the workspace isn't one</returns>
	public static P4XWorkspaceInfo? Find(DirectoryReference localRoot, string clientName, ILogger logger)
	{
		if (!OperatingSystem.IsWindows())
		{
			return null;
		}

		// A running service says which workspaces it mounted, and where
		FileReference? manifestFile = GetManifestFile();
		P4XMount? mount = (manifestFile != null) ? FindMount(ReadManifest(manifestFile, logger), localRoot) : null;
		if (mount != null)
		{
			// p4x would sync the client of the mount while UGS records the state of its own
			if (!String.Equals(mount.ClientName, clientName, StringComparison.OrdinalIgnoreCase))
			{
				return new P4XWorkspaceInfo(mount, null, $"{localRoot} is the mount of the p4x virtual workspace {mount.Id}, not of the client {clientName} UGS has for it: open the workspace of the mount in UGS instead.");
			}
			if (!mount.Ready)
			{
				return new P4XWorkspaceInfo(mount, null, $"{localRoot} is a p4x virtual workspace that the p4x service is still mounting; sync again once it's mounted.");
			}
			FileReference? executable = FindExecutable(mount.ProcessId);
			if (executable == null)
			{
				return new P4XWorkspaceInfo(mount, null, $"{localRoot} is a p4x virtual workspace, but UGS can't find {ExecutableName} to sync it with: put it in the PATH.");
			}
			return new P4XWorkspaceInfo(mount, executable, null);
		}

		// The service isn't running, or hasn't mounted the workspace: the store still knows it as a virtual workspace, which p4 sync
		// must not write to
		DirectoryReference? storeDir = GetStoreDirectory();
		if (storeDir != null)
		{
			FileReference clonesFile = FileReference.Combine(storeDir, "clones.txt");
			string? clonesText;
			try
			{
				clonesText = FileReference.Exists(clonesFile) ? FileReference.ReadAllText(clonesFile) : null;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				// Unknown: syncing with Perforce could write every file into the folder of a virtual workspace
				logger.LogDebug(ex, "Couldn't read {File}", clonesFile);
				return new P4XWorkspaceInfo(null, null, $"UGS couldn't read {clonesFile} to tell whether {localRoot} is a p4x virtual workspace ({ex.Message}); sync again.");
			}
			if (clonesText != null && IsWorkspaceListed(clonesText, clientName, localRoot))
			{
				return new P4XWorkspaceInfo(null, null, $"The client {clientName} is a p4x virtual workspace, but the p4x service hasn't mounted it: start the service with 'p4x service start', check 'p4x service ping', and sync again.");
			}
		}
		return null;
	}

	/// <summary>
	/// Whether the workspace at the given root is a p4x virtual workspace that isn't mounted, because the service is stopped or
	/// being upgraded or the workspace is paused: the store lists it, and the folder the service mounts it on doesn't exist.
	/// Nothing may create that folder, nor files in it: p4x can't mount the workspace on a folder that isn't empty.
	/// </summary>
	/// <param name="localRoot">The root of the workspace</param>
	/// <param name="clientName">The Perforce client of the workspace, or null for a workspace of any client</param>
	/// <returns>True when the folder is missing and is where a virtual workspace mounts, and when the folder is missing and the
	/// list of virtual workspaces exists but can't be read (creating the folder could keep a workspace from mounting); false
	/// otherwise</returns>
	public static bool IsOffline(DirectoryReference localRoot, string? clientName)
	{
		if (!OperatingSystem.IsWindows() || DirectoryReference.Exists(localRoot))
		{
			return false;
		}
		DirectoryReference? storeDir = GetStoreDirectory();
		if (storeDir == null)
		{
			return false;
		}
		FileReference clonesFile = FileReference.Combine(storeDir, "clones.txt");
		if (!FileReference.Exists(clonesFile))
		{
			return false;
		}
		try
		{
			return IsWorkspaceListed(FileReference.ReadAllText(clonesFile), clientName, localRoot);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			return true;
		}
	}

	/// <summary>
	/// What UGS says of a p4x virtual workspace that isn't mounted (<see cref="IsOffline"/>)
	/// </summary>
	/// <param name="localRoot">The root of the workspace</param>
	/// <returns>The message</returns>
	public static string GetOfflineMessage(DirectoryReference localRoot)
		=> $"{localRoot} is offline: it's a p4x virtual workspace that the p4x service hasn't mounted, because the service is stopped or being upgraded, or the workspace is paused.\nUGS leaves the folder alone until p4x mounts it again, since p4x can't mount the workspace on a folder with files in it. Retry once it's mounted.";

	/// <summary>
	/// Finds the mount that holds the given folder
	/// </summary>
	/// <param name="mounts">The mounts of the manifest</param>
	/// <param name="localRoot">The folder to look for</param>
	/// <returns>The mount whose root is the folder or one of its parents, or null when there is none</returns>
	public static P4XMount? FindMount(IReadOnlyList<P4XMount> mounts, DirectoryReference localRoot)
	{
		foreach (P4XMount mount in mounts)
		{
			if (localRoot == mount.Root || localRoot.IsUnderDirectory(mount.Root))
			{
				return mount;
			}
		}
		return null;
	}

	/// <summary>
	/// Reads the mounts of the manifest of a running service
	/// </summary>
	/// <param name="manifestFile">The manifest</param>
	/// <param name="logger">Logger for a manifest that can't be read</param>
	/// <returns>The mounts of the manifest; none when it doesn't exist, can't be read, or its service is gone</returns>
	static IReadOnlyList<P4XMount> ReadManifest(FileReference manifestFile, ILogger logger)
	{
		string text;
		try
		{
			if (!FileReference.Exists(manifestFile))
			{
				return [];
			}
			text = FileReference.ReadAllText(manifestFile);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			logger.LogDebug(ex, "Couldn't read {File}", manifestFile);
			return [];
		}

		try
		{
			return ParseManifest(text, IsProcessRunning);
		}
		catch (JsonException ex)
		{
			logger.LogDebug(ex, "Couldn't parse {File}", manifestFile);
			return [];
		}
	}

	/// <summary>
	/// Parses a virtual drive manifest of protocol 1
	/// </summary>
	/// <param name="text">The text of the manifest</param>
	/// <param name="isProcessRunning">Whether the process of the given id, started at the given FILETIME, is running</param>
	/// <returns>The mounts of the manifest; none for another protocol, or when the process that wrote it is gone (a crash leaves it)</returns>
	public static IReadOnlyList<P4XMount> ParseManifest(string text, Func<int, long, bool> isProcessRunning)
	{
		using JsonDocument document = JsonDocument.Parse(text);
		JsonElement root = document.RootElement;
		if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("protocol", out JsonElement protocol) || protocol.ValueKind != JsonValueKind.Number || protocol.GetInt32() != 1)
		{
			return [];
		}
		if (!root.TryGetProperty("pid", out JsonElement pid) || pid.ValueKind != JsonValueKind.Number || !root.TryGetProperty("started", out JsonElement started) || started.ValueKind != JsonValueKind.Number)
		{
			return [];
		}
		int processId = pid.GetInt32();
		if (!isProcessRunning(processId, started.GetInt64()))
		{
			return [];
		}
		if (!root.TryGetProperty("mounts", out JsonElement mountsElement) || mountsElement.ValueKind != JsonValueKind.Array)
		{
			return [];
		}

		List<P4XMount> mounts = [];
		foreach (JsonElement mountElement in mountsElement.EnumerateArray())
		{
			string? id = GetString(mountElement, "id");
			string? mountRoot = GetString(mountElement, "root");
			if (String.IsNullOrEmpty(id) || String.IsNullOrEmpty(mountRoot))
			{
				continue;
			}
			bool ready = String.Equals(GetString(mountElement, "state"), "ready", StringComparison.Ordinal);
			mounts.Add(new P4XMount(id, new DirectoryReference(mountRoot), GetString(mountElement, "name"), ready, processId));
		}
		return mounts;
	}

	/// <summary>
	/// Whether a workspace is one of the virtual workspaces of a store: its client, mounted where the workspace is
	/// </summary>
	/// <param name="clonesText">The text of clones.txt of the store: a line per workspace of tab-separated fields, its client
	/// first and where it is mounted fifth (a drive, eg. "V:", or a folder)</param>
	/// <param name="clientName">The client of the workspace, or null for any client</param>
	/// <param name="localRoot">The root of the workspace</param>
	/// <returns>True when a line of the file is of the client, mounted on the root of the workspace or one of its parents</returns>
	public static bool IsWorkspaceListed(string clonesText, string? clientName, DirectoryReference localRoot)
	{
		foreach (string line in clonesText.Split('\n'))
		{
			string[] fields = line.TrimEnd('\r').Split('\t');
			if (fields.Length < 5 || (clientName != null && !String.Equals(fields[0], clientName, StringComparison.OrdinalIgnoreCase)) || fields[4].Length == 0)
			{
				continue;
			}
			// A drive is its root: "V:" alone would be the current folder of that drive
			string mountPath = (fields[4].Length == 2 && fields[4][1] == ':') ? fields[4] + Path.DirectorySeparatorChar : fields[4];
			try
			{
				DirectoryReference mountDir = new DirectoryReference(mountPath);
				if (localRoot == mountDir || localRoot.IsUnderDirectory(mountDir))
				{
					return true;
				}
			}
			catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException)
			{
				// Not a path: not this workspace
			}
		}
		return false;
	}

	/// <summary>
	/// Gets a string property of a JSON object
	/// </summary>
	/// <param name="element">The object</param>
	/// <param name="name">The name of the property</param>
	/// <returns>The value of the property, or null when it's missing or isn't a string</returns>
	static string? GetString(JsonElement element, string name)
		=> (element.ValueKind == JsonValueKind.Object && element.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String) ? value.GetString() : null;

	/// <summary>
	/// Whether the process that wrote a manifest is still running
	/// </summary>
	/// <param name="processId">The process id of the manifest</param>
	/// <param name="startedFileTime">The creation time of the process of the manifest, a FILETIME</param>
	/// <returns>True when a process of that id runs and was started then</returns>
	static bool IsProcessRunning(int processId, long startedFileTime)
	{
		try
		{
			using Process process = Process.GetProcessById(processId);
			TimeSpan difference = process.StartTime.ToUniversalTime() - DateTime.FromFileTimeUtc(startedFileTime);
			return difference.Duration() <= s_startTimeTolerance;
		}
		catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception or NotSupportedException)
		{
			return false;
		}
	}

	/// <summary>
	/// Finds the p4x program: the one the service runs, so that both are the same version, or else the one in the PATH
	/// </summary>
	/// <param name="serviceProcessId">The process of the service</param>
	/// <returns>The program, or null when none was found</returns>
	static FileReference? FindExecutable(int serviceProcessId)
	{
		try
		{
			using Process process = Process.GetProcessById(serviceProcessId);
			string? fileName = process.MainModule?.FileName;
			if (fileName != null && File.Exists(fileName))
			{
				return new FileReference(fileName);
			}
		}
		catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception or NotSupportedException)
		{
			// Looked for in the PATH below
		}

		string? path = Environment.GetEnvironmentVariable("PATH");
		if (path != null)
		{
			foreach (string dir in path.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
			{
				try
				{
					string candidate = Path.Join(dir, ExecutableName);
					if (File.Exists(candidate))
					{
						return new FileReference(candidate);
					}
				}
				catch (ArgumentException)
				{
					// Not a valid folder name
				}
			}
		}
		return null;
	}

	/// <summary>
	/// The virtual drive manifest of the service
	/// </summary>
	/// <returns>The manifest file, or null when the setting P4X_DRIVES_MANIFEST turns it off</returns>
	static FileReference? GetManifestFile()
	{
		string? setting = GetSetting("P4X_DRIVES_MANIFEST");
		if (String.Equals(setting, "off", StringComparison.OrdinalIgnoreCase))
		{
			return null;
		}
		if (!String.IsNullOrEmpty(setting))
		{
			return new FileReference(setting);
		}
		string programData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
		return String.IsNullOrEmpty(programData) ? null : new FileReference(Path.Join(programData, "VirtualDrives", "p4x.json"));
	}

	/// <summary>
	/// The folder of the store of the service
	/// </summary>
	/// <returns>The folder the setting P4X_SERVICE_STORE names, or the default one; null when neither is known</returns>
	static DirectoryReference? GetStoreDirectory()
	{
		string? setting = GetSetting("P4X_SERVICE_STORE");
		if (!String.IsNullOrEmpty(setting))
		{
			return new DirectoryReference(setting);
		}
		string localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
		return String.IsNullOrEmpty(localAppData) ? null : new DirectoryReference(Path.Join(localAppData, "p4x", "service"));
	}

	/// <summary>
	/// Reads a setting of p4x as p4x does: the environment variable of its name, or what 'p4x set' stored for the user
	/// </summary>
	/// <param name="name">The name of the setting</param>
	/// <returns>The value of the setting, or null when it isn't set</returns>
	static string? GetSetting(string name)
	{
		string? value = Environment.GetEnvironmentVariable(name);
		if (!String.IsNullOrEmpty(value))
		{
			return value;
		}
		if (OperatingSystem.IsWindows())
		{
			try
			{
				using RegistryKey? key = Registry.CurrentUser.OpenSubKey(SettingsKey);
				return key?.GetValue(name) as string;
			}
			catch (Exception ex) when (ex is System.Security.SecurityException or UnauthorizedAccessException or IOException)
			{
				return null;
			}
		}
		return null;
	}
}
