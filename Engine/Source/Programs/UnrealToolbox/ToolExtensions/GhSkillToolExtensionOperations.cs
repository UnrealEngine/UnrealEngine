// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>Installs packages that contain only skills through the private GitHub CLI.</summary>
	sealed class GhSkillToolExtensionOperations
	{
		public const string Kind = "skillPackage";
		sealed record PackageReceipt(string SourceUrl, string SourceRef, string Commit, string ContentHash);
		sealed record PreparedPackage(string Directory, string ContentHash, string? Commit);
		sealed record Inventory(IReadOnlyDictionary<string, string> Paths, ToolExtensionProcessResult Result);
		sealed class SignInRequiredException(string displayName) : Exception
		{
			public string DisplayName { get; } = displayName;
		}
		readonly string _dataDirectory;
		readonly string _userDirectory;
		readonly Func<string, string?> _readEnvironmentVariable;
		readonly IToolExtensionProcessRunner _processRunner;
		readonly IToolExtensionInstallStateStore _installStateStore;
		readonly ILogger _logger;
		readonly IManagedGhCli _gh;
		static readonly SemaphoreSlim s_installLock = new SemaphoreSlim(1, 1);
		// gh skill install copies only skills, and a package's skills can rely on these parts, so a package that has any of them is refused.
		static readonly (string Name, string ManifestProperty, string? DefaultPath)[] s_nonSkillParts =
		{
			("hooks", "hooks", "hooks"),
			("MCP configuration", "mcpServers", ".mcp.json"),
			("commands", "commands", "commands"),
			("subagents", "agents", "agents"),
			("plugin dependencies", "dependencies", null),
		};
		readonly object _cacheLock = new object();
		readonly Dictionary<string, (DateTimeOffset Created, Task<Inventory> Task)> _inventoryCache = new Dictionary<string, (DateTimeOffset, Task<Inventory>)>(PathComparer);
		static StringComparer PathComparer => OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

		public GhSkillToolExtensionOperations(string dataDirectory, IManagedGhCli gh, IToolExtensionProcessRunner processRunner,
			IToolExtensionInstallStateStore installStateStore, ILogger logger, string? userDirectory = null, Func<string, string?>? readEnvironmentVariable = null)
		{
			_dataDirectory = dataDirectory;
			_userDirectory = userDirectory ?? Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
			_readEnvironmentVariable = readEnvironmentVariable ?? Environment.GetEnvironmentVariable;
			_processRunner = processRunner;
			_installStateStore = installStateStore;
			_logger = logger;
			_gh = gh;
		}

		public static bool IsAgent(string? agent)
			=> agent is "codex" or "claude-code" or "opencode" or "github-copilot";

		public void InvalidateStateCache()
		{
			lock (_cacheLock)
			{
				_inventoryCache.Clear();
			}
		}

		public async Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, string agent, CancellationToken cancellationToken)
		{
			if (!TryGetDestination(extension, agent, out string root, out string error))
			{
				return ToolExtensionState.Invalid(error);
			}
			ToolExtensionInstallRecord? record = _installStateStore.GetRecord(extension);
			if (record?.SkillNames == null || record.SkillFiles == null)
			{
				return ToolExtensionState.NotInstalled;
			}
			if (!PathComparer.Equals(root, record.SkillDirectory))
			{
				return ToolExtensionState.ReinstallAvailable("The selected skill directory changed.");
			}
			Dictionary<string, string> files = await ReadSnapshotAsync(root, record.SkillNames, cancellationToken);
			if (!SameSnapshot(files, record.SkillFiles))
			{
				return IsUnchangedSubset(files, record.SkillFiles)
					? ToolExtensionState.ReinstallAvailable("Some installed skill files are missing.")
					: ToolExtensionState.Unknown("Installed skills have locally changed files. Existing content will be preserved.");
			}
			if (!String.Equals(extension.Version, record.Version, StringComparison.Ordinal)
				|| !String.Equals(extension.PackageSourceUrl, record.PackageSourceUrl, StringComparison.Ordinal)
				|| !String.Equals(extension.PackageSourceRef, record.PackageSourceRef, StringComparison.Ordinal))
			{
				return ToolExtensionState.UpdateAvailable("A different skill package release is selected.");
			}
			if (extension.ToolDir != null && (await PreparePackageAsync(extension, cancellationToken)).ContentHash != record.SourceHash)
			{
				return ToolExtensionState.ReinstallAvailable("The local skill package changed.");
			}
			Inventory inventory = await GetInventoryAsync(root, cancellationToken);
			if (!inventory.Result.Started || inventory.Result.ExitCode != 0)
			{
				return ToolExtensionState.Unknown(inventory.Result.StartErrorMessage ?? "Toolbox could not verify installed skills.");
			}
			return record.SkillNames.All(name => InventoryContains(inventory, root, name))
				? ToolExtensionState.Installed
				: ToolExtensionState.Unknown("Some installed skills could not be found.");
		}

		public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, string agent, CancellationToken cancellationToken)
			=> InstallAsync(extension, agent, null, cancellationToken);

		public async Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, string agent, IToolExtensionAuthentication? authentication, CancellationToken cancellationToken)
		{
			if (!TryGetDestination(extension, agent, out string root, out string error))
			{
				return new ToolExtensionInstallResult(false, error) { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}
			await s_installLock.WaitAsync(cancellationToken);
			string? prepared = null;
			int installedCount = 0;
			List<string> replaced = new List<string>();
			List<string> published = new List<string>();
			bool committed = false;
			try
			{
				PreparedPackage package = await PreparePackageAsync(extension, authentication, cancellationToken);
				List<string> otherParts = await FindNonSkillPartsAsync(package.Directory, cancellationToken);
				if (otherParts.Count > 0)
				{
					string list = otherParts.Count == 1 ? otherParts[0] : String.Join(", ", otherParts.Take(otherParts.Count - 1)) + " and " + otherParts[^1];
					return new ToolExtensionInstallResult(false, $"The package also has {list}, which Toolbox cannot install for this agent. Nothing was installed.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
				}
				Directory.CreateDirectory(root);
				prepared = Path.Combine(root, $".toolbox-{Guid.NewGuid():N}.staging");
				Directory.CreateDirectory(prepared);
				ToolExtensionProcessResult install = await _gh.RunAsync(new[]
				{
					"skill", "install", package.Directory, "--from-local", "--all", "--allow-hidden-dirs", "--agent", agent, "--dir", prepared,
				}, package.Directory, cancellationToken);
				if (!install.Started || install.ExitCode != 0)
				{
					return ProcessFailure("Skill preparation", install);
				}
				string[] names = Directory.GetDirectories(prepared)
					.Where(directory => File.Exists(Path.Combine(directory, "SKILL.md")))
					.Select(directory => Path.GetFileName(directory)).Order(StringComparer.Ordinal).ToArray();
				if (names.Length == 0)
				{
					return new ToolExtensionInstallResult(false, "The selected package did not produce any installable skills.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
				}
				Dictionary<string, string> expected = await ReadSnapshotAsync(prepared, names, cancellationToken);
				ToolExtensionInstallRecord? previous = _installStateStore.GetRecord(extension);
				bool ownsPrevious = previous?.SkillNames != null && previous.SkillFiles != null && PathComparer.Equals(root, previous.SkillDirectory);
				ToolExtensionInstallRecord[] shared = _installStateStore.GetOtherSkillRecords(extension)
					.Where(record => PathComparer.Equals(root, record.SkillDirectory) && record.SkillNames != null && record.SkillFiles != null).ToArray();
				string[] affected = names.Concat(ownsPrevious ? previous!.SkillNames! : Array.Empty<string>()).Distinct(PathComparer).ToArray();
				affected = affected.Where(name => names.Contains(name, PathComparer) || !shared.Any(record => record.SkillNames!.Contains(name, PathComparer))).ToArray();
				Dictionary<string, Dictionary<string, string>> checkedFiles = new Dictionary<string, Dictionary<string, string>>(PathComparer);
				foreach (string name in affected)
				{
					string destination = Path.Combine(root, name);
					if (File.Exists(destination))
					{
						return Conflict(name);
					}
					Dictionary<string, string> existing = await ReadSnapshotAsync(root, new[] { name }, cancellationToken);
					Dictionary<string, string> incoming = SelectSkill(expected, name);
					if (shared.Any(record => record.SkillNames!.Contains(name, PathComparer) && !SameSnapshot(incoming, SelectSkill(record.SkillFiles!, name))))
					{
						return new ToolExtensionInstallResult(false, $"Skill '{name}' is also used by another Toolbox installation with different content. Existing files were preserved.");
					}
					if (Directory.Exists(destination) && !SameSnapshot(existing, incoming))
					{
						if (!ownsPrevious || !previous!.SkillNames!.Contains(name, PathComparer)
							|| !IsUnchangedSubset(existing, SelectSkill(previous.SkillFiles!, name)))
						{
							return Conflict(name);
						}
					}
					checkedFiles[name] = existing;
				}

				foreach (string name in affected)
				{
					cancellationToken.ThrowIfCancellationRequested();
					string destination = Path.Combine(root, name);
					if (!SameSnapshot(checkedFiles[name], await ReadSnapshotAsync(root, new[] { name }, cancellationToken)) || File.Exists(destination))
					{
						throw new IOException($"Skill '{name}' changed during installation.");
					}
					if (names.Contains(name, PathComparer) && Directory.Exists(destination) && SameSnapshot(checkedFiles[name], SelectSkill(expected, name)))
					{
						continue;
					}
					if (Directory.Exists(destination))
					{
						Directory.Move(destination, Path.Combine(prepared, ".previous-" + name));
						replaced.Add(name);
					}
					if (names.Contains(name, PathComparer))
					{
						Directory.Move(Path.Combine(prepared, name), destination);
						published.Add(name);
						installedCount++;
					}
				}
				InvalidateStateCache();
				Inventory inventory = await GetInventoryAsync(root, cancellationToken);
				if (!inventory.Result.Started || inventory.Result.ExitCode != 0
					|| !names.All(name => InventoryContains(inventory, root, name))
					|| !SameSnapshot(expected, await ReadSnapshotAsync(root, names, cancellationToken)))
				{
					throw new IOException("Toolbox could not verify all installed skill files.");
				}
				_installStateStore.SetRecord(extension, new ToolExtensionInstallRecord
				{
					Version = extension.Version,
					SourceHash = package.ContentHash,
					InstalledAtUtc = DateTimeOffset.UtcNow,
					PackageSourceUrl = extension.PackageSourceUrl,
					PackageSourceRef = extension.PackageSourceRef,
					PackageCommit = package.Commit,
					SkillDirectory = root,
					SkillNames = names,
					SkillFiles = expected,
				});
				committed = true;
				return new ToolExtensionInstallResult(true, installedCount == 0 ? "Adopted matching installed skills." : "Installed skills.") { ExitCode = 0 };
			}
			catch (SignInRequiredException ex)
			{
				return new ToolExtensionInstallResult(false, $"Sign in to {ex.DisplayName} to continue.")
				{
					AuthenticationDisplayName = ex.DisplayName,
					ErrorKind = ToolboxTelemetryErrorKind.Auth,
				};
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is HttpRequestException || ex is InvalidOperationException || ex is JsonException)
			{
				_logger.LogWarning(ex, "Tool Extension {OperationName} failed for {Host} {Kind} {Id}: {Message}",
					"Install skills", extension.Host, extension.Kind, extension.Id, "Skill installation could not complete.");
				string prefix = published.Count > 0 || replaced.Count > 0 ? $"Installation did not complete. Recovery files are retained at {prepared}. " : String.Empty;
				return new ToolExtensionInstallResult(false, prefix + ex.Message) { ErrorKind = ToolCatalog.ClassifyErrorKind(ex) };
			}
			finally
			{
				if (prepared != null)
				{
					if (!committed && (published.Count > 0 || replaced.Count > 0))
					{
						// Retain both versions when an interrupted install needs recovery.
						foreach (string name in published.AsEnumerable().Reverse())
						{
							TryMoveDirectory(Path.Combine(root, name), Path.Combine(prepared, ".interrupted-" + name));
						}
						foreach (string name in replaced.AsEnumerable().Reverse())
						{
							TryMoveDirectory(Path.Combine(prepared, ".previous-" + name), Path.Combine(root, name));
						}
					}
					else
					{
						TryDeleteDirectory(prepared);
					}
				}
				InvalidateStateCache();
				s_installLock.Release();
			}
		}

		public async Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, string agent, CancellationToken cancellationToken)
		{
			if (!TryGetDestination(extension, agent, out string root, out string error))
			{
				return new ToolExtensionInstallResult(false, error) { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}
			await s_installLock.WaitAsync(cancellationToken);
			string? retired = null;
			List<string> moved = new List<string>();
			bool committed = false;
			try
			{
				ToolExtensionInstallRecord? record = _installStateStore.GetRecord(extension);
				if (record?.SkillNames == null || record.SkillFiles == null || !PathComparer.Equals(root, record.SkillDirectory))
				{
					return new ToolExtensionInstallResult(false, "Toolbox has no matching skill installation record. Existing files were preserved.");
				}
				Dictionary<string, string> files = await ReadSnapshotAsync(root, record.SkillNames, cancellationToken);
				if (!IsUnchangedSubset(files, record.SkillFiles))
				{
					return new ToolExtensionInstallResult(false, "Installed skills contain local changes. Existing files were preserved.");
				}
				if (Directory.Exists(root))
				{
					string[] sharedNames = _installStateStore.GetOtherSkillRecords(extension)
						.Where(other => PathComparer.Equals(root, other.SkillDirectory) && other.SkillNames != null).SelectMany(other => other.SkillNames!).ToArray();
					retired = Path.Combine(root, $".toolbox-{Guid.NewGuid():N}.dead");
					Directory.CreateDirectory(retired);
					foreach (string name in record.SkillNames)
					{
						if (sharedNames.Contains(name, PathComparer))
						{
							continue;
						}
						cancellationToken.ThrowIfCancellationRequested();
						if (!SameSnapshot(SelectSkill(files, name), await ReadSnapshotAsync(root, new[] { name }, cancellationToken)))
						{
							throw new IOException($"Skill '{name}' changed during removal.");
						}
						if (Directory.Exists(Path.Combine(root, name)))
						{
							Directory.Move(Path.Combine(root, name), Path.Combine(retired, name));
							moved.Add(name);
						}
					}
				}
				_installStateStore.RemoveRecord(extension);
				committed = true;
				return new ToolExtensionInstallResult(true, "Removed managed skills.") { ExitCode = 0 };
			}
			finally
			{
				if (retired != null)
				{
					if (committed)
					{
						TryDeleteDirectory(retired);
					}
					else
					{
						foreach (string name in moved.AsEnumerable().Reverse())
						{
							TryMoveDirectory(Path.Combine(retired, name), Path.Combine(root, name));
						}
					}
				}
				InvalidateStateCache();
				s_installLock.Release();
			}
		}

		internal bool TryGetDestination(ToolExtensionInfo extension, string agent, out string directory, out string error)
		{
			directory = String.Empty;
			error = String.Empty;
			string scope = extension.Parameters.GetValueOrDefault("scope", "user");
			if (!IsAgent(agent) || (scope != "user" && scope != "project"))
			{
				error = "Select a supported agent and user or project scope.";
				return false;
			}
			try
			{
				if (scope == "project")
				{
					string project = extension.Parameters.GetValueOrDefault("projectRoot", String.Empty);
					if (!Path.IsPathFullyQualified(project) || !Directory.Exists(project))
					{
						error = "Project-scope skill installation requires an existing selected project directory.";
						return false;
					}
					directory = Path.GetFullPath(Path.Combine(project, agent == "claude-code" ? ".claude" : ".agents", "skills"));
				}
				else
				{
					string relative = agent switch
					{
						"codex" => ".agents/skills",
						"claude-code" => ".claude/skills",
						"opencode" => ".config/opencode/skills",
						_ => ".copilot/skills",
					};
					string? claudeConfig = agent == "claude-code" ? _readEnvironmentVariable("CLAUDE_CONFIG_DIR") : null;
					directory = Path.GetFullPath(String.IsNullOrWhiteSpace(claudeConfig)
						? Path.Combine(_userDirectory, relative) : Path.Combine(claudeConfig, "skills"));
				}
				return true;
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is PathTooLongException)
			{
				error = "The selected skill destination is invalid.";
				return false;
			}
		}

		Task<PreparedPackage> PreparePackageAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> PreparePackageAsync(extension, null, cancellationToken);

		async Task<PreparedPackage> PreparePackageAsync(ToolExtensionInfo extension, IToolExtensionAuthentication? authentication, CancellationToken cancellationToken)
		{
			if (extension.ToolDir != null)
			{
				string source = Path.GetFullPath(Path.Combine(extension.ToolDir.FullName, extension.SourcePath ?? "."));
				string relative = Path.GetRelativePath(extension.ToolDir.FullName, source);
				if (Path.IsPathFullyQualified(relative) || relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal))
				{
					throw new InvalidOperationException("The skill source must stay inside its tool directory.");
				}
				if (File.Exists(source))
				{
					source = Path.GetDirectoryName(source)!;
				}
				return new PreparedPackage(source, await HashContentAsync(source, cancellationToken), null);
			}
			if (String.IsNullOrWhiteSpace(extension.PackageSourceUrl) || String.IsNullOrWhiteSpace(extension.PackageSourceRef))
			{
				throw new InvalidOperationException("The selected package release must provide a source URL and ref.");
			}
			string identity = extension.PackageSourceUrl + "\n" + extension.PackageSourceRef + "\n" + extension.Version;
			string key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity)))[..24];
			string cacheRoot = Path.Combine(_dataDirectory, "SkillPackages");
			string cache = Path.Combine(cacheRoot, key);
			string content = Path.Combine(cache, "content");
			string receiptPath = Path.Combine(cache, "ToolboxPackage.json");
			if (File.Exists(receiptPath) && Directory.Exists(content))
			{
				try
				{
					PackageReceipt? receipt = JsonSerializer.Deserialize<PackageReceipt>(await File.ReadAllTextAsync(receiptPath, cancellationToken));
					if (receipt?.SourceUrl == extension.PackageSourceUrl && receipt.SourceRef == extension.PackageSourceRef
						&& receipt.ContentHash == await HashContentAsync(content, cancellationToken))
					{
						return new PreparedPackage(content, receipt.ContentHash, receipt.Commit);
					}
				}
				catch (JsonException ex)
				{
					_logger.LogWarning(ex, "Tool Extension {OperationName} failed for {Host} {Kind} {Id}: {Message}",
						"Read package receipt", extension.Host, extension.Kind, extension.Id, "The cached skill package receipt could not be read.");
				}
			}

			ToolExtensionProcessOptions? processOptions = authentication == null ? null : await authentication.GetProcessOptionsAsync(extension, false, cancellationToken);
			if (authentication != null && processOptions == null)
			{
				throw new SignInRequiredException(authentication.DisplayName);
			}
			Directory.CreateDirectory(cacheRoot);
			string staging = Path.Combine(cacheRoot, $".{key}.{Guid.NewGuid():N}.staging");
			string stagedContent = Path.Combine(staging, "content");
			string hooks = Path.Combine(staging, "empty-hooks");
			Directory.CreateDirectory(hooks);
			try
			{
				await RunGitAsync(new[] { "init", "--quiet", stagedContent }, staging, processOptions, cancellationToken);
				await RunGitAsync(new[] { "-C", stagedContent, "-c", "protocol.ext.allow=never", "fetch", "--depth=1", "--no-tags", "--", extension.PackageSourceUrl, extension.PackageSourceRef }, staging, processOptions, cancellationToken);
				await RunGitAsync(new[] { "-C", stagedContent, "-c", "core.hooksPath=" + hooks, "checkout", "--quiet", "--detach", "FETCH_HEAD" }, staging, processOptions, cancellationToken);
				string commit = (await RunGitAsync(new[] { "-C", stagedContent, "rev-parse", "HEAD" }, staging, processOptions, cancellationToken)).StandardOutput.Trim();
				string hash = await HashContentAsync(stagedContent, cancellationToken);
				PackageReceipt receipt = new PackageReceipt(extension.PackageSourceUrl, extension.PackageSourceRef, commit, hash);
				await File.WriteAllTextAsync(Path.Combine(staging, "ToolboxPackage.json"), JsonSerializer.Serialize(receipt), cancellationToken);
				cancellationToken.ThrowIfCancellationRequested();
				if (Directory.Exists(cache))
				{
					string retired = cache + $".{Guid.NewGuid():N}.dead";
					Directory.Move(cache, retired);
					TryDeleteDirectory(retired);
				}
				Directory.Move(staging, cache);
				return new PreparedPackage(content, hash, commit);
			}
			finally
			{
				TryDeleteDirectory(staging);
			}
		}

		static async Task<List<string>> FindNonSkillPartsAsync(string directory, CancellationToken cancellationToken)
		{
			string manifestPath = Path.Combine(directory, ".claude-plugin", "plugin.json");
			using JsonDocument? manifest = File.Exists(manifestPath) ? JsonDocument.Parse(await File.ReadAllTextAsync(manifestPath, cancellationToken)) : null;
			List<string> parts = new List<string>();
			foreach ((string name, string property, string? defaultPath) in s_nonSkillParts)
			{
				bool present = defaultPath != null && (File.Exists(Path.Combine(directory, defaultPath)) || Directory.Exists(Path.Combine(directory, defaultPath)));
				if (present || (manifest != null && Declares(manifest.RootElement, property)))
				{
					parts.Add(name);
				}
			}
			return parts;
		}

		static bool Declares(JsonElement manifest, string property)
			=> manifest.ValueKind == JsonValueKind.Object && manifest.TryGetProperty(property, out JsonElement value) && value.ValueKind switch
			{
				JsonValueKind.Null or JsonValueKind.False => false,
				JsonValueKind.Array => value.GetArrayLength() > 0,
				JsonValueKind.Object => value.EnumerateObject().Any(),
				JsonValueKind.String => !String.IsNullOrWhiteSpace(value.GetString()),
				_ => true,
			};

		async Task<ToolExtensionProcessResult> RunGitAsync(IReadOnlyList<string> arguments, string directory, ToolExtensionProcessOptions? processOptions, CancellationToken cancellationToken)
		{
			HashSet<string> protocols = new HashSet<string>(new[] { "file", "git", "http", "https", "ssh" }, StringComparer.Ordinal);
			string? inheritedProtocols = _readEnvironmentVariable("GIT_ALLOW_PROTOCOL");
			if (inheritedProtocols != null)
			{
				protocols.IntersectWith(inheritedProtocols.Split(':'));
			}
			Dictionary<string, string?> environment = new Dictionary<string, string?>(processOptions?.Environment ?? new Dictionary<string, string?>())
			{
				["GIT_TERMINAL_PROMPT"] = "0",
				["GIT_ALLOW_PROTOCOL"] = String.Join(':', protocols),
			};
			ToolExtensionProcessResult result = await _processRunner.RunAsync("git", arguments, (processOptions ?? new ToolExtensionProcessOptions()) with
			{
				WorkingDirectory = directory,
				Environment = environment,
			}, cancellationToken);
			if (!result.Started || result.ExitCode != 0)
			{
				throw new InvalidOperationException("Skill package staging failed. " + ProcessDetails(result));
			}
			return result;
		}

		Task<Inventory> GetInventoryAsync(string root, CancellationToken cancellationToken)
		{
			Task<Inventory> task;
			lock (_cacheLock)
			{
				if (!_inventoryCache.TryGetValue(root, out (DateTimeOffset Created, Task<Inventory> Task) cached)
					|| DateTimeOffset.UtcNow - cached.Created > TimeSpan.FromSeconds(30) || cached.Task.IsFaulted || cached.Task.IsCanceled)
				{
					task = QueryInventoryAsync(root);
					_inventoryCache[root] = (DateTimeOffset.UtcNow, task);
				}
				else
				{
					task = cached.Task;
				}
			}
			return task.WaitAsync(cancellationToken);
		}

		async Task<Inventory> QueryInventoryAsync(string root)
		{
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
			Dictionary<string, string> paths = new Dictionary<string, string>(StringComparer.Ordinal);
			try
			{
				ToolExtensionProcessResult result = await _gh.RunAsync(new[] { "skill", "list", "--dir", root, "--json", "skillName,path,sourceURL" }, root, timeout.Token);
				if (result.Started && result.ExitCode == 0)
				{
					using JsonDocument document = JsonDocument.Parse(result.StandardOutput);
					if (document.RootElement.ValueKind != JsonValueKind.Array)
					{
						throw new JsonException("The skill inventory must be an array.");
					}
					foreach (JsonElement item in document.RootElement.EnumerateArray())
					{
						if (item.ValueKind != JsonValueKind.Object
							|| !item.TryGetProperty("skillName", out JsonElement nameElement) || nameElement.ValueKind != JsonValueKind.String
							|| !item.TryGetProperty("path", out JsonElement pathElement) || pathElement.ValueKind != JsonValueKind.String)
						{
							throw new JsonException("A skill inventory entry is invalid.");
						}
						string? name = nameElement.GetString();
						string? path = pathElement.GetString();
						if (!String.IsNullOrWhiteSpace(name) && !String.IsNullOrWhiteSpace(path) && Path.IsPathFullyQualified(path))
						{
							paths[name] = Path.GetFullPath(path);
						}
					}
				}
				return new Inventory(paths, result);
			}
			catch (OperationCanceledException) when (timeout.IsCancellationRequested)
			{
				return new Inventory(paths, new ToolExtensionProcessResult(-1, false, "The skill inventory query timed out."));
			}
			catch (Exception ex) when (ex is JsonException || ex is ArgumentException || ex is NotSupportedException)
			{
				_logger.LogWarning(ex, "Tool Extension query failed: {Message}", "The installed skill inventory is invalid.");
				return new Inventory(new Dictionary<string, string>(), new ToolExtensionProcessResult(-1, false, "The installed skill inventory is invalid."));
			}
		}

		static bool InventoryContains(Inventory inventory, string root, string name)
			=> inventory.Paths.TryGetValue(name, out string? path) && PathComparer.Equals(Path.TrimEndingDirectorySeparator(path), Path.Combine(root, name));

		static ToolExtensionInstallResult Conflict(string name)
			=> new ToolExtensionInstallResult(false, $"Skill '{name}' already contains different files. Existing content was preserved.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };

		static ToolExtensionInstallResult ProcessFailure(string operation, ToolExtensionProcessResult result)
			=> new ToolExtensionInstallResult(false, operation + " failed. " + ProcessDetails(result))
			{
				ExitCode = result.ExitCode,
				ErrorKind = result.Started ? ToolboxTelemetryErrorKind.ProcessFailed : ToolboxTelemetryErrorKind.MissingHost,
			};

		static string ProcessDetails(ToolExtensionProcessResult result)
			=> result.StartErrorMessage ?? (String.IsNullOrWhiteSpace(result.StandardError) ? "Check Toolbox logs for details." : result.StandardError.Split('\n')[0].Trim());

		static bool SameSnapshot(IReadOnlyDictionary<string, string> left, IReadOnlyDictionary<string, string> right)
			=> left.Count == right.Count && left.All(pair => right.TryGetValue(pair.Key, out string? hash) && hash == pair.Value);

		static bool IsUnchangedSubset(IReadOnlyDictionary<string, string> files, IReadOnlyDictionary<string, string> expected)
			=> files.All(pair => expected.TryGetValue(pair.Key, out string? hash) && hash == pair.Value);

		static Dictionary<string, string> SelectSkill(IReadOnlyDictionary<string, string> files, string name)
			=> files.Where(pair => pair.Key.StartsWith(name + "/", StringComparison.Ordinal)).ToDictionary(pair => pair.Key, pair => pair.Value, StringComparer.Ordinal);

		static async Task<Dictionary<string, string>> ReadSnapshotAsync(string root, IEnumerable<string> names, CancellationToken cancellationToken)
		{
			Dictionary<string, string> files = new Dictionary<string, string>(StringComparer.Ordinal);
			Stack<string> directories = new Stack<string>();
			foreach (string name in names)
			{
				if (String.IsNullOrWhiteSpace(name) || Path.IsPathRooted(name)
					|| name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || name.IndexOfAny(new[] { '/', '\\' }) >= 0 || name is "." or "..")
				{
					throw new InvalidDataException("An installed skill record has an invalid name.");
				}
				string directory = Path.Combine(root, name);
				if (Directory.Exists(directory))
				{
					directories.Push(directory);
				}
			}
			while (directories.TryPop(out string? current))
			{
				cancellationToken.ThrowIfCancellationRequested();
				if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
				{
					files[Path.GetRelativePath(root, current).Replace('\\', '/') + "/"] = "LINK";
					continue;
				}
				files[Path.GetRelativePath(root, current).Replace('\\', '/') + "/"] = "DIRECTORY";
				foreach (string path in Directory.EnumerateFileSystemEntries(current))
				{
					FileAttributes attributes = File.GetAttributes(path);
					string relative = Path.GetRelativePath(root, path).Replace('\\', '/');
					if ((attributes & FileAttributes.ReparsePoint) != 0)
					{
						files[relative] = "LINK";
					}
					else if ((attributes & FileAttributes.Directory) != 0)
					{
						directories.Push(path);
					}
					else
					{
						files[relative] = await HashFileAsync(path, cancellationToken);
					}
				}
			}
			return files;
		}

		static async Task<string> HashFileAsync(string path, CancellationToken cancellationToken)
		{
			await using FileStream stream = File.OpenRead(path);
			return Convert.ToHexString(await SHA256.HashDataAsync(stream, cancellationToken));
		}

		static async Task<string> HashContentAsync(string root, CancellationToken cancellationToken)
		{
			using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
			EnumerationOptions options = new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = false };
			foreach (string file in Directory.EnumerateFiles(root, "*", options).Order(StringComparer.Ordinal))
			{
				string relative = Path.GetRelativePath(root, file).Replace('\\', '/');
				if (relative.StartsWith(".git/", StringComparison.Ordinal))
				{
					continue;
				}
				hash.AppendData(Encoding.UTF8.GetBytes(relative + "\0"));
				hash.AppendData(Encoding.ASCII.GetBytes(await HashFileAsync(file, cancellationToken)));
			}
			return Convert.ToHexString(hash.GetHashAndReset());
		}

		void TryMoveDirectory(string source, string destination)
		{
			try
			{
				if (Directory.Exists(source))
				{
					Directory.Move(source, destination);
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Tool Extension {OperationName} failed for {Host} {Kind} {Id}: {Message}",
					"Recover skills", "Toolbox", Kind, String.Empty, "Skill recovery files were retained. Check the local exception for their location.");
			}
		}

		void TryDeleteDirectory(string directory)
		{
			try
			{
				if (Directory.Exists(directory))
				{
					Directory.Delete(directory, true);
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Tool Extension {OperationName} failed for {Host} {Kind} {Id}: {Message}",
					"Clean skill staging", "Toolbox", Kind, String.Empty, "Skill staging cleanup could not complete.");
			}
		}
	}
}
