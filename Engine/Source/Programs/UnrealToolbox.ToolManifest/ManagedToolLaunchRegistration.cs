// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Runtime.Versioning;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Win32;

namespace UnrealToolbox
{
	/// <summary>The observed state of a Toolbox startup launcher.</summary>
	public sealed record ToolStartupStatus(int Schema, bool Enabled, string? ExternalTrigger);

	internal sealed record ToolLaunchShortcut(string TargetPath, string Arguments, string WorkingDirectory, string Description);
	internal sealed record ToolLaunchRegistrationPlatform(string ProgramsDirectory, string StartupDirectory, string CommonStartupDirectory,
		Func<string> ReadUserPath, Action<string> WriteUserPath, Func<string, ToolLaunchShortcut> ReadShortcut,
		Action<string, ToolLaunchShortcut> WriteShortcut, Func<string, bool> IsStartupEnabled, Action<string> EnableStartup, Action<string> DisableStartup);

	/// <summary>Maintains stable Windows registrations without selecting an active deployment.</summary>
	public static class ManagedToolLaunchRegistration
	{
		sealed class RegistrationState
		{
			public int Schema { get; set; } = 1;
			public string CatalogFile { get; set; } = String.Empty;
			public string DefaultToolsRoot { get; set; } = String.Empty;
			public Dictionary<string, string> OwnedFiles { get; set; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			public Dictionary<string, StartupPreference> Startup { get; set; } = new Dictionary<string, StartupPreference>(StringComparer.Ordinal);
		}

		sealed class StartupPreference
		{
			public bool Enabled { get; set; }
			public string? ExternalTrigger { get; set; }
		}

		/// <summary>Creates missing invariant entries before activation, preserving existing registrations and user edits.</summary>
		public static void Prepare(string dataDir, string toolId, IReadOnlyDictionary<string, ToolLauncher>? launchers, string catalogFile, string defaultToolsRoot)
		{
			if (OperatingSystem.IsWindows())
			{
				Prepare(dataDir, toolId, launchers, catalogFile, defaultToolsRoot, CreatePlatform());
			}
		}

		internal static void Prepare(string dataDir, string toolId, IReadOnlyDictionary<string, ToolLauncher>? launchers, string catalogFile, string defaultToolsRoot, ToolLaunchRegistrationPlatform platform, bool refreshOwned = false)
		{
			if (launchers == null || launchers.Count == 0)
			{
				return;
			}
			if (!Path.IsPathFullyQualified(catalogFile) || !Path.IsPathFullyQualified(defaultToolsRoot))
			{
				throw new ArgumentException("The catalog and default tools root must be fully qualified.");
			}
			ToolManifestValidationIssue? error = ToolManifestValidator.Validate(new ToolConfig { Launchers = launchers.ToDictionary(entry => entry.Key, entry => entry.Value) }, null)
				.Issues.FirstOrDefault(issue => issue.Severity == ToolManifestValidationSeverity.Error);
			if (error != null)
			{
				throw new InvalidDataException($"Invalid launcher declaration at {error.Path}: {error.Message}");
			}
			using IDisposable stateLock = AcquireStateLock(dataDir, toolId);
			RegistrationState state = Load(dataDir, toolId);
			state.CatalogFile = Path.GetFullPath(catalogFile);
			state.DefaultToolsRoot = Path.GetFullPath(defaultToolsRoot);
			Save(dataDir, toolId, state);
			AddFile(dataDir, toolId, state, GetBootstrapPath(dataDir, toolId), Encoding.UTF8.GetBytes(CreateBootstrap(toolId)), refreshOwned);
			foreach ((string launcherId, ToolLauncher launcher) in launchers)
			{
				ToolLaunchPaths.ValidateIdentifier(launcherId, nameof(launchers));
				AddFile(dataDir, toolId, state, GetLauncherPath(dataDir, toolId, launcherId), Encoding.UTF8.GetBytes(CreateWrapper(toolId, launcherId, commandAlias: false)), refreshOwned);
				if (launcher.CommandAlias != null)
				{
					ToolLaunchPaths.ValidateIdentifier(launcher.CommandAlias, nameof(launchers));
					AddFile(dataDir, toolId, state, GetAliasPath(dataDir, launcher.CommandAlias), Encoding.UTF8.GetBytes(CreateWrapper(toolId, launcherId, commandAlias: true)), refreshOwned);
				}
				if (launcher.StartMenuName != null)
				{
					AddShortcut(dataDir, toolId, state, GetStartMenuPath(platform, launcher.StartMenuName), CreateShortcut(dataDir, toolId, launcherId, startup: false), platform, refreshOwned);
				}
			}
			if (launchers.Values.Any(launcher => launcher.CommandAlias != null))
			{
				string commandDirectory = Path.Combine(Path.GetFullPath(dataDir), "Commands");
				string userPath = platform.ReadUserPath();
				if (!userPath.Split(';').Any(entry => SamePath(Environment.ExpandEnvironmentVariables(entry.Trim().Trim('"')), commandDirectory)))
				{
					platform.WriteUserPath(userPath + (userPath.Length == 0 || userPath.EndsWith(';') ? String.Empty : ";") + commandDirectory);
				}
			}
		}

		/// <summary>Restores missing invariant entries and removes obsolete owned entries after successful finalization.</summary>
		public static void Complete(string dataDir, string toolId, IReadOnlyDictionary<string, ToolLauncher>? launchers, string catalogFile, string defaultToolsRoot)
		{
			if (OperatingSystem.IsWindows())
			{
				Complete(dataDir, toolId, launchers, catalogFile, defaultToolsRoot, CreatePlatform());
			}
		}

		internal static void Complete(string dataDir, string toolId, IReadOnlyDictionary<string, ToolLauncher>? launchers, string catalogFile, string defaultToolsRoot, ToolLaunchRegistrationPlatform platform)
		{
			Prepare(dataDir, toolId, launchers, catalogFile, defaultToolsRoot, platform, refreshOwned: true);
			if (!File.Exists(GetStatePath(dataDir, toolId)))
			{
				return;
			}
			using IDisposable stateLock = AcquireStateLock(dataDir, toolId);
			RegistrationState state = Load(dataDir, toolId);
			HashSet<string> desired = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (launchers?.Count > 0)
			{
				desired.Add(GetBootstrapPath(dataDir, toolId));
			}
			foreach ((string launcherId, ToolLauncher launcher) in launchers ?? new Dictionary<string, ToolLauncher>())
			{
				desired.Add(GetLauncherPath(dataDir, toolId, launcherId));
				if (launcher.CommandAlias != null)
				{
					desired.Add(GetAliasPath(dataDir, launcher.CommandAlias));
				}
				if (launcher.StartMenuName != null)
				{
					desired.Add(GetStartMenuPath(platform, launcher.StartMenuName));
				}
				if (launcher.Startup && state.Startup.TryGetValue(launcherId, out StartupPreference? preference) && preference.Enabled && preference.ExternalTrigger == null)
				{
					desired.Add(GetStartupPath(platform, toolId, launcherId));
				}
			}
			foreach (string file in state.OwnedFiles.Keys.Where(file => !desired.Contains(file)).ToArray())
			{
				RemoveIfOwned(state, file);
			}
			Save(dataDir, toolId, state);
		}

		/// <summary>Removes unchanged Toolbox-owned registrations. External startup triggers and user edits are retained.</summary>
		public static void RemoveOwned(string dataDir, string toolId)
		{
			if (!File.Exists(GetStatePath(dataDir, toolId)))
			{
				return;
			}
			using IDisposable stateLock = AcquireStateLock(dataDir, toolId);
			RegistrationState state = Load(dataDir, toolId);
			foreach (string file in state.OwnedFiles.Keys.ToArray())
			{
				RemoveIfOwned(state, file);
			}
			Save(dataDir, toolId, state);
		}

		/// <summary>Gets an invariant launcher path suitable for application-owned client registrations.</summary>
		public static string GetLauncherPath(string dataDir, string toolId, string launcherId)
		{
			ToolLaunchPaths.ValidateIdentifier(launcherId, nameof(launcherId));
			return Path.Combine(ToolLaunchPaths.GetToolDirectory(dataDir, toolId), launcherId + ".cmd");
		}

		/// <summary>Reads effective startup preference and trigger presence without taking a launch lease.</summary>
		public static ToolStartupStatus GetStartupStatus(string dataDir, string toolId, string launcherId)
		{
			if (!OperatingSystem.IsWindows())
			{
				throw new PlatformNotSupportedException("Toolbox startup registration currently requires Windows.");
			}
			return GetStartupStatus(dataDir, toolId, launcherId, CreatePlatform());
		}

		internal static ToolStartupStatus GetStartupStatus(string dataDir, string toolId, string launcherId, ToolLaunchRegistrationPlatform platform)
		{
			EnsureStartupLauncher(dataDir, toolId, launcherId);
			using IDisposable stateLock = AcquireStateLock(dataDir, toolId);
			return GetStartupStatus(Load(dataDir, toolId), platform, toolId, launcherId);
		}

		/// <summary>Updates sign-in preference. A supplied external trigger adopts its existing Windows enabled or disabled state.</summary>
		/// <remarks>Omit the external trigger to explicitly re-enable a disabled entry. Disabling an adopted trigger updates Windows approval without changing its file.</remarks>
		public static ToolStartupStatus SetStartup(string dataDir, string toolId, string launcherId, bool enabled, string? externalTrigger = null)
		{
			if (!OperatingSystem.IsWindows())
			{
				throw new PlatformNotSupportedException("Toolbox startup registration currently requires Windows.");
			}
			return SetStartup(dataDir, toolId, launcherId, enabled, externalTrigger, CreatePlatform());
		}

		internal static ToolStartupStatus SetStartup(string dataDir, string toolId, string launcherId, bool enabled, string? externalTrigger, ToolLaunchRegistrationPlatform platform)
		{
			EnsureStartupLauncher(dataDir, toolId, launcherId);
			if (externalTrigger != null)
			{
				if (!Path.IsPathFullyQualified(externalTrigger)
					|| (!SamePath(Path.GetDirectoryName(externalTrigger), platform.StartupDirectory) && !SamePath(Path.GetDirectoryName(externalTrigger), platform.CommonStartupDirectory)))
				{
					throw new ArgumentException("The external trigger must be an absolute file in the user or shared Startup folder.", nameof(externalTrigger));
				}
				ToolLaunchPaths.ValidateExistingPath(externalTrigger);
				if (!File.Exists(externalTrigger))
				{
					throw new FileNotFoundException("The external Startup trigger does not exist.", externalTrigger);
				}
				externalTrigger = Path.GetFullPath(externalTrigger);
			}
			using IDisposable stateLock = AcquireStateLock(dataDir, toolId);
			RegistrationState state = Load(dataDir, toolId);
			if (!state.Startup.TryGetValue(launcherId, out StartupPreference? preference))
			{
				preference = new StartupPreference();
				state.Startup.Add(launcherId, preference);
			}
			preference.ExternalTrigger = externalTrigger ?? preference.ExternalTrigger;
			if (enabled && externalTrigger == null && preference.ExternalTrigger != null)
			{
				try
				{
					_ = File.GetAttributes(preference.ExternalTrigger);
				}
				catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException)
				{
					preference.ExternalTrigger = null;
				}
			}
			preference.Enabled = enabled;
			string ownedStartup = GetStartupPath(platform, toolId, launcherId);
			if (preference.ExternalTrigger != null || !enabled)
			{
				RemoveIfOwned(state, ownedStartup);
			}
			else
			{
				AddShortcut(dataDir, toolId, state, ownedStartup, CreateShortcut(dataDir, toolId, launcherId, startup: true), platform);
			}
			if (enabled && externalTrigger == null)
			{
				platform.EnableStartup(preference.ExternalTrigger ?? ownedStartup);
			}
			else if (!enabled && preference.ExternalTrigger != null)
			{
				platform.DisableStartup(preference.ExternalTrigger);
			}
			Save(dataDir, toolId, state);
			return GetStartupStatus(state, platform, toolId, launcherId);
		}

		static void EnsureStartupLauncher(string dataDir, string toolId, string launcherId)
		{
			if (!ToolLaunchResolver.Resolve(dataDir, toolId, launcherId).Launcher.Startup)
			{
				throw new InvalidOperationException("The current launcher does not declare startup capability.");
			}
		}

		static ToolStartupStatus GetStartupStatus(RegistrationState state, ToolLaunchRegistrationPlatform platform, string toolId, string launcherId)
		{
			state.Startup.TryGetValue(launcherId, out StartupPreference? preference);
			string? external = preference?.ExternalTrigger;
			bool enabled = preference?.Enabled == true && platform.IsStartupEnabled(external ?? GetStartupPath(platform, toolId, launcherId));
			return new ToolStartupStatus(1, enabled, external);
		}

		internal static (string CatalogFile, string DefaultToolsRoot) GetCatalogLocation(string dataDir, string toolId)
		{
			using IDisposable stateLock = AcquireStateLock(dataDir, toolId);
			RegistrationState state = Load(dataDir, toolId);
			if (!Path.IsPathFullyQualified(state.CatalogFile) || !Path.IsPathFullyQualified(state.DefaultToolsRoot))
			{
				throw new InvalidDataException("No Toolbox catalog is registered for this tool. Open Toolbox and install the tool first.");
			}
			return (state.CatalogFile, state.DefaultToolsRoot);
		}

		static string GetAliasPath(string dataDir, string alias) => Path.Combine(Path.GetFullPath(dataDir), "Commands", alias + ".cmd");
		static string GetStartMenuPath(ToolLaunchRegistrationPlatform platform, string name)
		{
			if (!ToolLaunchPaths.IsShortcutName(name))
			{
				throw new ArgumentException("The Start menu name must be a Windows file name.", nameof(name));
			}
			return Path.Combine(platform.ProgramsDirectory, "Unreal Toolbox", name + ".lnk");
		}
		static string GetStartupPath(ToolLaunchRegistrationPlatform platform, string toolId, string launcherId) => Path.Combine(platform.StartupDirectory, "Unreal Toolbox - " + toolId + " - " + launcherId + ".lnk");
		static string GetBootstrapPath(string dataDir, string toolId) => Path.Combine(ToolLaunchPaths.GetToolDirectory(dataDir, toolId), "LauncherBootstrap.ps1");
		static string GetStatePath(string dataDir, string toolId) => Path.Combine(ToolLaunchPaths.GetToolDirectory(dataDir, toolId), "Registration.json");
		static string HashFile(string file) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(file)));

		static RegistrationState Load(string dataDir, string toolId)
		{
			string file = GetStatePath(dataDir, toolId);
			byte[]? bytes = FileTransaction.ReadAllBytes(new FileReference(file));
			if (bytes == null)
			{
				return new RegistrationState();
			}
			RegistrationState state = JsonSerializer.Deserialize<RegistrationState>(bytes, ToolManifestJson.SerializerOptions)
				?? throw new InvalidDataException("The Toolbox launch registration is invalid.");
			if (state.Schema != 1 || state.OwnedFiles == null || state.Startup == null)
			{
				throw new InvalidDataException("The Toolbox launch registration has an unsupported schema.");
			}
			state.OwnedFiles = new Dictionary<string, string>(state.OwnedFiles, StringComparer.OrdinalIgnoreCase);
			return state;
		}

		static void Save(string dataDir, string toolId, RegistrationState state)
		{
			string file = GetStatePath(dataDir, toolId);
			Directory.CreateDirectory(Path.GetDirectoryName(file)!);
			using FileTransactionStream stream = FileTransaction.OpenWrite(new FileReference(file));
			JsonSerializer.Serialize(stream, state, ToolManifestJson.SerializerOptions);
			stream.CompleteTransaction();
		}

		static void AddFile(string dataDir, string toolId, RegistrationState state, string file, byte[] content, bool refreshOwned)
		{
			string hash;
			if (File.Exists(file))
			{
				byte[] existing = File.ReadAllBytes(file);
				hash = Convert.ToHexString(SHA256.HashData(existing));
				if (!existing.AsSpan().SequenceEqual(content))
				{
					if (!IsOwned(state, file))
					{
						throw new IOException($"A launcher entry already exists and has been changed: {file}");
					}
					if (refreshOwned)
					{
						hash = PublishFile(file, hash, temporaryFile => File.WriteAllBytes(temporaryFile, content));
					}
				}
			}
			else
			{
				hash = PublishFile(file, null, temporaryFile => File.WriteAllBytes(temporaryFile, content));
			}
			state.OwnedFiles[file] = hash;
			Save(dataDir, toolId, state);
		}

		static void AddShortcut(string dataDir, string toolId, RegistrationState state, string file, ToolLaunchShortcut shortcut, ToolLaunchRegistrationPlatform platform, bool refreshOwned = false)
		{
			string hash;
			if (File.Exists(file))
			{
				hash = HashFile(file);
				if (!SameShortcut(platform.ReadShortcut(file), shortcut))
				{
					if (!IsOwned(state, file))
					{
						throw new IOException($"A shortcut already exists and has been changed: {file}");
					}
					if (refreshOwned)
					{
						hash = PublishFile(file, hash, temporaryFile => platform.WriteShortcut(temporaryFile, shortcut));
					}
				}
			}
			else
			{
				hash = PublishFile(file, null, temporaryFile => platform.WriteShortcut(temporaryFile, shortcut));
			}
			state.OwnedFiles[file] = hash;
			Save(dataDir, toolId, state);
		}

		static bool SameShortcut(ToolLaunchShortcut left, ToolLaunchShortcut right)
			=> String.Equals(left.TargetPath, right.TargetPath, StringComparison.OrdinalIgnoreCase)
				&& String.Equals(left.WorkingDirectory, right.WorkingDirectory, StringComparison.OrdinalIgnoreCase)
				&& left.Arguments == right.Arguments && left.Description == right.Description;

		static string PublishFile(string file, string? expectedHash, Action<string> writeFile)
		{
			string directory = Path.GetDirectoryName(file)!;
			Directory.CreateDirectory(directory);
			// Keep incomplete artifacts inert when the destination is Startup.
			string temporaryFile = Path.Combine(directory, ".toolbox-" + Guid.NewGuid().ToString("N") + ".tmp");
			try
			{
				writeFile(temporaryFile);
				string hash;
				using (FileStream stream = new FileStream(temporaryFile, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
				{
					stream.Flush(flushToDisk: true);
					hash = Convert.ToHexString(SHA256.HashData(stream));
				}
				if (expectedHash == null)
				{
					File.Move(temporaryFile, file);
				}
				else
				{
					if (!File.Exists(file) || HashFile(file) != expectedHash)
					{
						throw new IOException($"A launcher entry already exists and has been changed: {file}");
					}
					File.Replace(temporaryFile, file, null);
				}
				return hash;
			}
			finally
			{
				File.Delete(temporaryFile);
			}
		}

		static bool IsOwned(RegistrationState state, string file)
			=> state.OwnedFiles.TryGetValue(file, out string? expected) && File.Exists(file) && HashFile(file) == expected;

		static void RemoveIfOwned(RegistrationState state, string file)
		{
			if (IsOwned(state, file))
			{
				File.Delete(file);
			}
			state.OwnedFiles.Remove(file);
		}

		static IDisposable AcquireStateLock(string dataDir, string toolId)
		{
			string identity = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(GetStatePath(dataDir, toolId).ToUpperInvariant())));
			Mutex mutex = new Mutex(false, "UnrealToolbox-LaunchRegistration-" + identity);
			bool entered;
			try
			{
				entered = mutex.WaitOne(TimeSpan.FromSeconds(10));
			}
			catch (AbandonedMutexException)
			{
				entered = true;
			}
			if (!entered)
			{
				mutex.Dispose();
				throw new TimeoutException("Another process is updating this tool's launch registrations.");
			}
			return new MutexLease(mutex);
		}

		sealed class MutexLease(Mutex mutex) : IDisposable
		{
			public void Dispose()
			{
				mutex.ReleaseMutex();
				mutex.Dispose();
			}
		}

		internal static string CreateWrapper(string toolId, string launcherId, bool commandAlias)
		{
			string bootstrap = commandAlias ? @"%~dp0..\Launchers\" + toolId + @"\LauncherBootstrap.ps1" : @"%~dp0LauncherBootstrap.ps1";
			return "@echo off\r\n@rem Unreal Toolbox stable launcher v1 " + toolId + "/" + launcherId + "\r\n"
				+ "setlocal DisableDelayedExpansion\r\n"
				+ "\"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + bootstrap + "\" " + launcherId + " -- %*\r\nexit /b %errorlevel%\r\n";
		}

		internal static string CreateBootstrap(string toolId)
		{
			ToolLaunchPaths.ValidateIdentifier(toolId, nameof(toolId));
			return """
				$ErrorActionPreference='Stop'
				try {
				    $cli=(Get-ItemProperty -LiteralPath 'Registry::HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\App Paths\UnrealToolbox.Cli.exe' -Name '(default)').'(default)'
				    if (-not [IO.Path]::IsPathRooted($cli) -or -not [IO.File]::Exists($cli)) { throw 'The registered Toolbox CLI is missing. Open Toolbox first.' }
				    $match=[regex]::Match([Environment]::CommandLine, '^(?:"[^"]*"|[^ \t]+)[ \t]+-NoLogo[ \t]+-NoProfile[ \t]+-NonInteractive[ \t]+-ExecutionPolicy[ \t]+Bypass[ \t]+-File[ \t]+"[^"]+"[ \t]+(?<launcher>[A-Za-z0-9_.-]+)[ \t]+--(?:[ \t](?<tail>[\s\S]*))?$')
				    if (-not $match.Success) { throw 'The Toolbox launcher arguments are invalid.' }
				    $dataDir=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
				    $encoded=[Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($match.Groups['tail'].Value))
				    $start=New-Object Diagnostics.ProcessStartInfo
				    $start.FileName=$cli
				    $start.UseShellExecute=$false
				    $start.WorkingDirectory=[Environment]::CurrentDirectory
				    $quotedDataDir=$dataDir -replace '(\\+)$','$1$1'
				    $start.Arguments='tool run __TOOL_ID__ '+$match.Groups['launcher'].Value+' --data-dir "'+$quotedDataDir+'" --raw-arguments-base64 "'+$encoded+'" --'
				    $child=[Diagnostics.Process]::Start($start)
				    try { $child.WaitForExit(); exit $child.ExitCode } finally { $child.Dispose() }
				} catch {
				    [Console]::Error.WriteLine('Unreal Toolbox launcher failed: '+$_.Exception.Message)
				    exit 1
				}
				""".Replace("__TOOL_ID__", toolId, StringComparison.Ordinal) + "\r\n";
		}

		static ToolLaunchShortcut CreateShortcut(string dataDir, string toolId, string launcherId, bool startup)
		{
			string script = "$ErrorActionPreference='Stop'\n$cli=(Get-ItemProperty -LiteralPath 'Registry::HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\UnrealToolbox.Cli.exe' -Name '(default)').'(default)'\n"
				+ "& $cli 'tool' 'run' '" + toolId + "' '" + launcherId + "' '--data-dir' '" + Path.GetFullPath(dataDir).Replace("'", "''", StringComparison.Ordinal) + "' "
				+ (startup ? "'--startup' " : "") + "'--'\nexit $LASTEXITCODE";
			string powershell = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "System32", "WindowsPowerShell", "v1.0", "powershell.exe");
			return new ToolLaunchShortcut(powershell, "-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand " + Convert.ToBase64String(Encoding.Unicode.GetBytes(script)),
				Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Unreal Toolbox stable launcher v1 " + toolId + "/" + launcherId);
		}

		static bool SamePath(string? left, string? right)
		{
			if (String.IsNullOrWhiteSpace(left) || String.IsNullOrWhiteSpace(right))
			{
				return false;
			}
			try
			{
				return String.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(left)), Path.TrimEndingDirectorySeparator(Path.GetFullPath(right)), OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal);
			}
			catch (Exception exception) when (exception is ArgumentException or NotSupportedException or PathTooLongException)
			{
				return false;
			}
		}

		[SupportedOSPlatform("windows")]
		static ToolLaunchRegistrationPlatform CreatePlatform()
			=> new ToolLaunchRegistrationPlatform(Environment.GetFolderPath(Environment.SpecialFolder.Programs), Environment.GetFolderPath(Environment.SpecialFolder.Startup),
				Environment.GetFolderPath(Environment.SpecialFolder.CommonStartup),
				() =>
				{
					using RegistryKey? key = Registry.CurrentUser.OpenSubKey("Environment");
					return ReadUserPath(key);
				},
				value =>
				{
					using RegistryKey key = Registry.CurrentUser.CreateSubKey("Environment");
					WriteUserPath(key, value);
					string commandDirectory = value.Split(';')[^1];
					Environment.SetEnvironmentVariable("PATH", (Environment.GetEnvironmentVariable("PATH") ?? String.Empty).TrimEnd(';') + ";" + commandDirectory);
					SendMessageTimeout(new IntPtr(0xffff), 0x1a, IntPtr.Zero, "Environment", 2, 1000, out UIntPtr _);
				}, ReadShortcut, WriteShortcut, IsStartupEnabled, EnableStartup, DisableStartup);

		[SupportedOSPlatform("windows")]
		internal static string ReadUserPath(RegistryKey? key)
			=> (string?)key?.GetValue("Path", null, RegistryValueOptions.DoNotExpandEnvironmentNames) ?? String.Empty;

		[SupportedOSPlatform("windows")]
		internal static void WriteUserPath(RegistryKey key, string value)
		{
			RegistryValueKind kind = key.GetValue("Path", null, RegistryValueOptions.DoNotExpandEnvironmentNames) == null ? RegistryValueKind.String : key.GetValueKind("Path");
			key.SetValue("Path", value, kind);
		}

		[SupportedOSPlatform("windows")]
		static bool IsStartupEnabled(string file)
		{
			if (!File.Exists(file))
			{
				return false;
			}
			using RegistryKey? key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\StartupFolder");
			return key?.GetValue(Path.GetFileName(file)) is not byte[] data || data.Length == 0 || data[0] is not (3 or 7);
		}

		[SupportedOSPlatform("windows")]
		internal static void EnableStartup(string file)
		{
			using RegistryKey? key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\StartupFolder", writable: true);
			if (key?.GetValue(Path.GetFileName(file)) is byte[] data && data.Length != 0 && data[0] is 3 or 7)
			{
				key.DeleteValue(Path.GetFileName(file), throwOnMissingValue: false);
			}
		}

		[SupportedOSPlatform("windows")]
		internal static void DisableStartup(string file)
		{
			using RegistryKey key = Registry.CurrentUser.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\StartupFolder");
			string name = Path.GetFileName(file);
			byte[]? previous = key.GetValue(name) as byte[];
			if (previous?.Length > 0 && previous[0] is 3 or 7)
			{
				return;
			}
			byte[] data = previous ?? new byte[12];
			if (data.Length < 12)
			{
				Array.Resize(ref data, 12);
			}
			data[0] = data[0] == 6 ? (byte)7 : (byte)3;
			BitConverter.GetBytes(DateTime.UtcNow.ToFileTimeUtc()).CopyTo(data, 4);
			key.SetValue(name, data, RegistryValueKind.Binary);
		}

		[SupportedOSPlatform("windows")]
		static ToolLaunchShortcut ReadShortcut(string file)
		{
			object instance = new ShellLink();
			try
			{
				IShellLinkW link = (IShellLinkW)instance;
				((IPersistFile)instance).Load(file, 0);
				StringBuilder buffer = new StringBuilder(32768);
				link.GetPath(buffer, buffer.Capacity, IntPtr.Zero, 4); // SLGP_RAWPATH
				string targetPath = buffer.ToString();
				buffer.Clear();
				link.GetArguments(buffer, buffer.Capacity);
				string arguments = buffer.ToString();
				buffer.Clear();
				link.GetWorkingDirectory(buffer, buffer.Capacity);
				string workingDirectory = buffer.ToString();
				buffer.Clear();
				link.GetDescription(buffer, buffer.Capacity);
				return new ToolLaunchShortcut(targetPath, arguments, workingDirectory, buffer.ToString());
			}
			finally
			{
				Marshal.FinalReleaseComObject(instance);
			}
		}

		[SupportedOSPlatform("windows")]
		static void WriteShortcut(string file, ToolLaunchShortcut shortcut)
		{
			object instance = new ShellLink();
			try
			{
				IShellLinkW link = (IShellLinkW)instance;
				link.SetPath(shortcut.TargetPath);
				link.SetArguments(shortcut.Arguments);
				link.SetWorkingDirectory(shortcut.WorkingDirectory);
				link.SetDescription(shortcut.Description);
				((IPersistFile)instance).Save(file, true);
			}
			finally
			{
				Marshal.FinalReleaseComObject(instance);
			}
		}

		[ComImport]
		[Guid("00021401-0000-0000-C000-000000000046")]
		sealed class ShellLink
		{
		}

		[ComImport]
		[Guid("000214F9-0000-0000-C000-000000000046")]
		[InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
		interface IShellLinkW
		{
			void GetPath([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder path, int length, IntPtr findData, uint flags);
			void GetIDList(out IntPtr itemIdList);
			void SetIDList(IntPtr itemIdList);
			void GetDescription([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder description, int length);
			void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string description);
			void GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder directory, int length);
			void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string directory);
			void GetArguments([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder arguments, int length);
			void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string arguments);
			void GetHotkey(out ushort hotkey);
			void SetHotkey(ushort hotkey);
			void GetShowCmd(out int showCommand);
			void SetShowCmd(int showCommand);
			void GetIconLocation([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder path, int length, out int iconIndex);
			void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string path, int iconIndex);
			void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string path, uint reserved);
			void Resolve(IntPtr window, uint flags);
			void SetPath([MarshalAs(UnmanagedType.LPWStr)] string path);
		}

		[DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
		[SupportedOSPlatform("windows")]
		static extern IntPtr SendMessageTimeout(IntPtr window, uint message, IntPtr wParam, string lParam, uint flags, uint timeout, out UIntPtr result);
	}
}
