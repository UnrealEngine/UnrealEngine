// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// <see cref="IToolMarketplace"/> implementation that discovers tools
	/// by delegating to the <c>ugs tools</c> CLI command.
	/// </summary>
	class UnrealGameSyncMarketplace : IToolMarketplace, IToolMarketplaceRefreshState, IAsyncDisposable
	{
		readonly UnrealGameSyncMarketplaceDeploySettings _deploySettings;
		readonly UnrealGameSyncInterop _interop;
		readonly JsonConfig<UnrealGameSyncMarketplaceSettings> _config;
		readonly ILogger _logger;
		readonly ToolboxSentry _sentry;
		readonly BackgroundTask _monitorTask;

		int _missingExecutableWarningLogged;
		List<ParsedToolInfo>? _cachedTools;
		HashSet<Guid> _enabledToolGuids = new HashSet<Guid>();

		/// <inheritdoc/>
		public event Action? OnStateChanged;

		/// <inheritdoc/>
		public bool IsConfigured => true;

		/// <inheritdoc/>
		public bool LastRefreshWasAuthoritative { get; private set; }

		/// <summary>Last complete installed-ID inventory, retained on failures. Null means no successful discovery yet.</summary>
		public IReadOnlySet<ToolId>? LastAuthoritativeInstalledToolIds { get; private set; }

		/// <summary>Validated Toolbox replacements from the last successful discovery. Null means no successful discovery yet.</summary>
		public IReadOnlyList<ToolMigrationEntry>? LastAuthoritativeToolboxMappings { get; private set; }

		readonly HashSet<string> _loggedMappingErrors = new HashSet<string>(StringComparer.Ordinal);

		/// <inheritdoc/>
		public ToolCatalogRefreshResult LastRefreshResult { get; private set; } = ToolCatalogRefreshResult.Failed;

		/// <summary>
		/// Deploy settings for this marketplace.
		/// </summary>
		public UnrealGameSyncMarketplaceDeploySettings DeploySettings => _deploySettings;

		/// <summary>
		/// Current marketplace settings.
		/// </summary>
		public UnrealGameSyncMarketplaceSettings Settings => _config.Current;

		/// <summary>
		/// The interop layer for communicating with the UGS CLI.
		/// </summary>
		public UnrealGameSyncInterop Interop => _interop;

		public UnrealGameSyncMarketplace(UnrealGameSyncMarketplaceDeploySettings deploySettings, UnrealGameSyncInterop interop, ILogger<UnrealGameSyncMarketplace> logger, ToolboxSentry? sentry = null)
			: this(deploySettings, interop, FileReference.Combine(Program.DataDir, "UnrealGameSyncMarketplace.json"), logger, sentry)
		{
		}

		internal UnrealGameSyncMarketplace(UnrealGameSyncMarketplaceDeploySettings deploySettings, UnrealGameSyncInterop interop, FileReference configFile, ILogger<UnrealGameSyncMarketplace> logger, ToolboxSentry? sentry = null)
		{
			_deploySettings = deploySettings;
			_interop = interop;
			_logger = logger;
			_sentry = sentry ?? ToolboxSentry.Disabled;
			_config = new JsonConfig<UnrealGameSyncMarketplaceSettings>(configFile);
			_config.LoadSettings();
			_monitorTask = BackgroundTask.StartNew(MonitorToolStatesAsync);
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			await _monitorTask.DisposeAsync();
		}

		async Task MonitorToolStatesAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				try
				{
					List<ParsedToolInfo> tools = await _interop.ListToolsAsync(cancellationToken);
					Interlocked.Exchange(ref _missingExecutableWarningLogged, 0);
					HashSet<Guid> currentEnabled = new HashSet<Guid>();
					foreach (ParsedToolInfo tool in tools)
					{
						if (tool.Enabled)
						{
							currentEnabled.Add(tool.ToolGuid);
						}
					}

					if (!currentEnabled.SetEquals(_enabledToolGuids))
					{
						_enabledToolGuids = currentEnabled;
						OnStateChanged?.Invoke();
					}
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (FileNotFoundException ex)
				{
					LogMissingExecutable(ex);
				}
				catch (Exception ex)
				{
					_logger.LogDebug(ex, "Error monitoring UGS tool states: {Message}", ex.Message);
				}

				await Task.Delay(TimeSpan.FromSeconds(30), cancellationToken);
			}
		}

		void LogMissingExecutable(FileNotFoundException exception)
		{
			if (Interlocked.Exchange(ref _missingExecutableWarningLogged, 1) == 0)
			{
				_logger.LogWarning(exception, "UnrealGameSync CLI is unavailable. Install UnrealGameSync or restore its CLI to refresh UGS-managed tools. Cached installed tools are retained.");
			}
		}

		/// <summary>
		/// Updates the marketplace settings, writes to disk, and fires <see cref="OnStateChanged"/>.
		/// </summary>
		public void UpdateSettings(UnrealGameSyncMarketplaceSettings settings)
		{
			if (_config.UpdateSettings(settings))
			{
				OnStateChanged?.Invoke();
			}
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
		{
			LastRefreshWasAuthoritative = false;
			LastRefreshResult = ToolCatalogRefreshResult.Failed;

			if (_config.LoadSettings())
			{
				OnStateChanged?.Invoke();
			}

			HashSet<Guid> updatesAvailable = new HashSet<Guid>();
			long startTimestamp = Stopwatch.GetTimestamp();
			try
			{
				(List<ParsedToolInfo> tools, List<ParsedToolUpdateInfo> updates) = await _interop.ListToolsAndUpdatesAsync(cancellationToken);
				Interlocked.Exchange(ref _missingExecutableWarningLogged, 0);
				_cachedTools = tools;
				_enabledToolGuids = new HashSet<Guid>(tools.Where(t => t.Enabled).Select(t => t.ToolGuid));
				foreach (ParsedToolUpdateInfo update in updates)
				{
					if (!update.IsNewInstall)
					{
						updatesAvailable.Add(update.ToolGuid);
					}
				}
				LastAuthoritativeInstalledToolIds = tools.Where(tool => tool.Enabled).Select(tool => tool.Id).ToHashSet();
				LastAuthoritativeToolboxMappings = tools.Where(tool => tool.ToolboxMapping != null).Select(tool => tool.ToolboxMapping!).ToList();
				foreach (ParsedToolInfo tool in tools.Where(tool => tool.ToolboxMappingError != null))
				{
					if (_loggedMappingErrors.Add($"{tool.Id}:{tool.ToolboxMappingError}"))
					{
						_logger.LogWarning("Ignoring the Toolbox replacement declared for UGS tool {ToolId}: {Error}", tool.Id, tool.ToolboxMappingError);
					}
				}
				LastRefreshWasAuthoritative = true;
				LastRefreshResult = ToolCatalogRefreshResult.Success;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (FileNotFoundException ex)
			{
				LogMissingExecutable(ex);
			}
			catch (Exception ex)
			{
				if (ex is TimeoutException)
				{
					_sentry.CaptureException(ex, "ugs.discovery", context: new Dictionary<string, object>
					{
						["command"] = "tools -List -CheckAvailableUpdates",
						["elapsed_ms"] = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds,
						["timeout_ms"] = _interop.DiscoveryTimeout.TotalMilliseconds,
						["cached_inventory_count"] = _cachedTools?.Count ?? 0,
						["fallback"] = _cachedTools == null ? "no_cached_inventory" : "cached_inventory",
					});
				}
				_logger.LogWarning(ex, "Error discovering tools and updates via ugs tools -List -CheckAvailableUpdates.");
			}

			IReadOnlyList<MarketplaceTool> result = BuildMarketplaceTools(_cachedTools, updatesAvailable, _interop);

			return result;
		}

		static IReadOnlyList<MarketplaceTool> BuildMarketplaceTools(List<ParsedToolInfo>? tools, HashSet<Guid> updatesAvailable, UnrealGameSyncInterop interop)
		{
			if (tools == null || tools.Count == 0)
			{
				return Array.Empty<MarketplaceTool>();
			}

			List<MarketplaceTool> result = new List<MarketplaceTool>();
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			string ugsExe = interop.UgsExe;

			foreach (ParsedToolInfo info in tools)
			{
				if (!info.Enabled)
				{
					continue;
				}

				// Capture for closure
				Guid toolGuid = info.ToolGuid;

				// Determine deployment IDs based on install/update state:
				// - Enabled with update: latest != current -> UI shows "Update available"
				// - Enabled without update: latest == current -> UI shows "Installed"
				bool hasUpdate = updatesAvailable.Contains(info.ToolGuid);
				ToolDeploymentId latestDeploymentId;
				if (hasUpdate)
				{
					latestDeploymentId = SynthesizeDeploymentId($"ugs:{info.ToolGuid}:latest");
				}
				else
				{
					latestDeploymentId = SynthesizeDeploymentId($"ugs:{info.ToolGuid}");
				}

				MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(latestDeploymentId, info.ToolGuid.ToString())
				{
					ExtractAsync = (_, ct) => interop.InstallToolAsync(toolGuid, ct)
				};

				// For tools already enabled in UGS, create CurrentDeployment so the catalog
				// recognizes them as installed.
				ToolDeploymentId currentDeploymentId;
				if (hasUpdate)
				{
					currentDeploymentId = SynthesizeDeploymentId($"ugs:{info.ToolGuid}:current");
				}
				else
				{
					currentDeploymentId = SynthesizeDeploymentId($"ugs:{info.ToolGuid}");
				}

				ToolConfig toolConfig = new ToolConfig();
				toolConfig.Hidden = true;
				toolConfig.UninstallCommand = CreateUninstallCommand(toolGuid, ugsExe);
				CurrentToolDeploymentInfo currentDeployment = new CurrentToolDeploymentInfo(currentDeploymentId, info.ToolGuid.ToString(), null, toolConfig);

				List<ToolId> depIds = new List<ToolId>();
				foreach (string depName in info.DependencyNames)
				{
					StringId sanitized = StringId.Sanitize(depName);
					if (!sanitized.IsEmpty)
					{
						depIds.Add(new ToolId(sanitized));
					}
				}

				result.Add(new MarketplaceTool(info.Id, info.Name, info.Description, null, deployment, source, currentDeployment, depIds));
			}

			return result;
		}

		/// <summary>
		/// Creates a <see cref="ToolCommand"/> that runs <c>ugs tools -Uninstall</c>.
		/// </summary>
		internal static ToolCommand CreateUninstallCommand(Guid toolGuid, string ugsExe)
		{
			ToolCommand command = new ToolCommand();
			command.FileName = ugsExe;
			command.Arguments = new List<string>
			{
				"tools",
				$"-Uninstall={toolGuid}"
			};
			return command;
		}

		internal static bool IsSyntheticDeployment(ToolDeploymentId id, string version)
		{
			return Guid.TryParse(version, out Guid toolGuid)
				&& (id == SynthesizeDeploymentId($"ugs:{toolGuid}")
					|| id == SynthesizeDeploymentId($"ugs:{toolGuid}:current")
					|| id == SynthesizeDeploymentId($"ugs:{toolGuid}:latest"));
		}

		static ToolDeploymentId SynthesizeDeploymentId(string input)
		{
			byte[] bytes = Encoding.UTF8.GetBytes(input);
#pragma warning disable CA5351 // MD5 is used here for ID synthesis, not for security
			byte[] hash = MD5.HashData(bytes);
#pragma warning restore CA5351
			return new ToolDeploymentId(new BinaryId(hash.AsSpan(0, BinaryId.NumBytes)));
		}
	}
}
