// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Installs Tool Extensions through deploy-configured host command adapters.
	/// </summary>
	class ConfiguredToolExtensionProvider : IToolExtensionProvider
	{
		readonly IToolExtensionProcessRunner _processRunner;
		readonly IToolExtensionInstallStateStore _installStateStore;
		readonly IReadOnlyList<ToolExtensionHostInfo> _hosts;
		readonly ILogger _logger;
		readonly GhSkillToolExtensionOperations? _skills;
		readonly IReadOnlyList<IToolExtensionAuthentication> _authentications;
		readonly object _queryCacheLockObject = new object();
		readonly Dictionary<string, CachedQueryTask> _queryCache = new Dictionary<string, CachedQueryTask>(StringComparer.Ordinal);
		static readonly TimeSpan s_queryCacheDuration = TimeSpan.FromSeconds(30);
		static readonly TimeSpan s_queryTimeout = TimeSpan.FromSeconds(30);
		readonly TimeSpan _queryCacheDuration;
		readonly TimeSpan _queryTimeout;

		public ConfiguredToolExtensionProvider(IToolExtensionProcessRunner processRunner, IToolExtensionInstallStateStore installStateStore, IReadOnlyList<ToolExtensionHostInfo> hosts, ILogger<ConfiguredToolExtensionProvider> logger, ToolExtensionsDeploySettings? settings = null, IEnumerable<IToolExtensionAuthentication>? authentications = null, IManagedGhCli? managedGhCli = null)
			: this(processRunner, installStateStore, hosts, logger, s_queryCacheDuration, s_queryTimeout,
				managedGhCli != null && hosts.Any(host => GhSkillToolExtensionOperations.IsAgent(host.Adapter?.SkillAgent))
					? new GhSkillToolExtensionOperations(Program.DataDir.FullName, managedGhCli, processRunner, installStateStore, logger)
					: null, authentications)
		{
			// Keep the shared manager's existing constructor call compatible.
			_ = settings;
		}

		internal ConfiguredToolExtensionProvider(IToolExtensionProcessRunner processRunner, IToolExtensionInstallStateStore installStateStore, IReadOnlyList<ToolExtensionHostInfo> hosts, ILogger<ConfiguredToolExtensionProvider> logger, TimeSpan queryCacheDuration, TimeSpan queryTimeout, GhSkillToolExtensionOperations? skills = null, IEnumerable<IToolExtensionAuthentication>? authentications = null)
		{
			_processRunner = processRunner;
			_installStateStore = installStateStore;
			_hosts = hosts;
			_logger = logger;
			_skills = skills;
			_authentications = authentications?.ToArray() ?? Array.Empty<IToolExtensionAuthentication>();
			_queryCacheDuration = queryCacheDuration;
			_queryTimeout = queryTimeout;
		}

		public bool CanInstall(ToolExtensionInfo extension)
		{
			if (!String.Equals(extension.Management, "install", StringComparison.OrdinalIgnoreCase) || String.IsNullOrWhiteSpace(extension.Id))
			{
				return false;
			}

			return TryGetSkillAgent(extension, out _) || TryGetAdapter(extension, out ToolExtensionHostAdapterDeploySettings? adapter)
				&& adapter.Install != null
				&& GetInstallTarget(adapter, extension) != null;
		}

		public bool CanUninstall(ToolExtensionInfo extension)
		{
			if (!String.Equals(extension.Management, "install", StringComparison.OrdinalIgnoreCase) || String.IsNullOrWhiteSpace(extension.Id))
			{
				return false;
			}

			return TryGetSkillAgent(extension, out _) || TryGetAdapter(extension, out ToolExtensionHostAdapterDeploySettings? adapter)
				&& adapter.Uninstall != null
				&& GetInstallTarget(adapter, extension) != null;
		}

		public async Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			if (TryGetSkillAgent(extension, out string skillAgent))
			{
				return await _skills!.GetStateAsync(extension, skillAgent, cancellationToken);
			}
			if (!TryGetAdapter(extension, out ToolExtensionHostAdapterDeploySettings? adapter))
			{
				return ToolExtensionState.ProviderUnavailable("No configured host adapter.");
			}
			if (!TryCreateInstallTarget(adapter, extension, out string? installTarget, out string? errorMessage))
			{
				return ToolExtensionState.Invalid(errorMessage ?? "Invalid extension target.");
			}
			if (adapter.Query == null)
			{
				return ToolExtensionState.Unknown("No query command configured.");
			}
			if (!TryCreateQueryIds(adapter, extension, installTarget, out IReadOnlyList<string>? queryIds, out errorMessage))
			{
				return ToolExtensionState.Invalid(errorMessage ?? "Invalid extension query id.");
			}

			ConfiguredExtensionQueryResult queryResult = await QueryInstalledExtensionsCachedAsync(adapter, extension, installTarget, cancellationToken);
			if (queryResult.State != null)
			{
				return queryResult.State;
			}

			IReadOnlyList<InstalledExtensionMatch> installedMatches = FindInstalledExtensionMatches(queryIds!, queryResult.InstalledExtensions);
			if (installedMatches.Count == 0)
			{
				return ToolExtensionState.NotInstalled;
			}

			InstalledExtensionMatch installedMatch = installedMatches[0];
			string installedVersion = installedMatch.Version;
			if (!IsInstalledVersionAccepted(adapter, extension.Version, installedVersion))
			{
				return ToolExtensionState.UpdateAvailable($"Installed version {installedVersion}, expected {extension.Version}.");
			}
			InstalledExtensionMatch? alternateMatch = installedMatches.FirstOrDefault(x => x.IsAlternate);
			if (alternateMatch != null)
			{
				return ToolExtensionState.ReinstallAvailable($"Legacy extension identity {alternateMatch.Id} is installed.");
			}

			if (TryGetSourceHash(extension, out string? sourceHash))
			{
				ToolExtensionInstallRecord? record = _installStateStore.GetRecord(extension);
				if (!String.IsNullOrWhiteSpace(record?.SourceHash) && !String.Equals(record.SourceHash, sourceHash, StringComparison.OrdinalIgnoreCase))
				{
					return ToolExtensionState.ReinstallAvailable("Local extension package changed.");
				}
			}

			return ToolExtensionState.Installed;
		}

		public void InvalidateStateCache()
		{
			ClearQueryCache();
			_skills?.InvalidateStateCache();
		}

		public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> InstallAsync(extension, false, cancellationToken);

		public Task<ToolExtensionInstallResult> UpdateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> InstallAsync(extension, true, cancellationToken);

		public async Task<ToolExtensionInstallResult> SignInAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			IToolExtensionAuthentication? authentication = _authentications.FirstOrDefault(source => source.CanAuthenticate(extension));
			if (authentication == null)
			{
				return new ToolExtensionInstallResult(false, "No sign-in provider available.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}
			ToolExtensionProcessOptions? options = await authentication.GetProcessOptionsAsync(extension, true, cancellationToken);
			return options == null
				? AuthenticationRequired(authentication)
				: new ToolExtensionInstallResult(true, $"Signed in to {authentication.DisplayName}.");
		}

		static ToolExtensionInstallResult AuthenticationRequired(IToolExtensionAuthentication authentication)
			=> new ToolExtensionInstallResult(false, $"Sign in to {authentication.DisplayName} to continue.")
			{
				AuthenticationDisplayName = authentication.DisplayName,
				ErrorKind = ToolboxTelemetryErrorKind.Auth,
			};

		async Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, bool update, CancellationToken cancellationToken)
		{
			IToolExtensionAuthentication? authentication = _authentications.FirstOrDefault(source => source.CanAuthenticate(extension));
			if (TryGetSkillAgent(extension, out string skillAgent))
			{
				return await _skills!.InstallAsync(extension, skillAgent, authentication, cancellationToken);
			}
			ToolExtensionProcessOptions? processOptions = authentication == null ? null : await authentication.GetProcessOptionsAsync(extension, false, cancellationToken);
			if (authentication != null && processOptions == null)
			{
				return AuthenticationRequired(authentication);
			}
			if (!TryGetAdapter(extension, out ToolExtensionHostAdapterDeploySettings? adapter))
			{
				return new ToolExtensionInstallResult(false, "No configured host adapter.") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost };
			}
			if (adapter.Install == null)
			{
				return new ToolExtensionInstallResult(false, "No install command configured.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}
			if (!TryCreateInstallTarget(adapter, extension, out string? installTarget, out string? errorMessage))
			{
				return new ToolExtensionInstallResult(false, errorMessage ?? "Invalid extension target.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}

			IReadOnlyList<InstalledExtensionMatch> installedMatches = Array.Empty<InstalledExtensionMatch>();
			if (update && adapter.Update != null && adapter.Query != null)
			{
				if (!TryCreateQueryIds(adapter, extension, installTarget, out IReadOnlyList<string>? queryIds, out errorMessage) || queryIds!.Count == 0)
				{
					return new ToolExtensionInstallResult(false, $"Update state query failed: {errorMessage ?? "No extension query id configured."}") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
				}
				ConfiguredExtensionQueryResult queryResult = await QueryInstalledExtensionsWithTimeoutAsync(adapter, extension, installTarget, cancellationToken);
				if (queryResult.State != null)
				{
					ToolExtensionInstallResult queryFailure = new ToolExtensionInstallResult(false, $"Update state query failed: {queryResult.State.Message}")
					{
						ExitCode = queryResult.ExitCode,
						ErrorKind = queryResult.ErrorKind,
					};
					_logger.LogWarning("Tool Extension query failed: {Message}", queryFailure.Message);
					return queryFailure;
				}
				installedMatches = FindInstalledExtensionMatches(queryIds, queryResult.InstalledExtensions);
				update = installedMatches.Any(x => !x.IsAlternate);
			}
			else if (adapter.Uninstall != null && adapter.Query != null && adapter.Query.AlternateIdTemplates.Count > 0)
			{
				installedMatches = await GetInstalledExtensionMatchesAsync(adapter, extension, installTarget, cancellationToken);
				if (update && installedMatches.Count > 0 && installedMatches.All(x => x.IsAlternate))
				{
					update = false;
				}
			}
			IReadOnlyList<string> legacyInstallTargets = adapter.Uninstall == null
				? Array.Empty<string>()
				: installedMatches.Where(x => x.IsAlternate).Select(x => x.Id).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();

			foreach (ToolExtensionCommandDeploySettings command in adapter.PreInstall)
			{
				bool versionDependentCondition = command.SkipIfQueryMatches?.MatchProperties.Values.Any(value => value.Contains("$(version)", StringComparison.OrdinalIgnoreCase)) == true;
				if (command.SkipIfQueryMatches != null && (!versionDependentCondition || !String.IsNullOrWhiteSpace(extension.Version)))
				{
					(bool matches, ToolExtensionInstallResult? checkFailure) = await CheckPreInstallConditionAsync(adapter, command.SkipIfQueryMatches, extension, installTarget, processOptions, cancellationToken);
					if (checkFailure != null)
					{
						return checkFailure;
					}
					if (matches)
					{
						continue;
					}
				}
				CommandRunResult preInstallResult = await RunCommandCandidatesAsync(adapter, command.Arguments, extension, installTarget, processOptions, cancellationToken);
				ToolExtensionInstallResult? failure = CreateInstallFailure(adapter, preInstallResult, command, "Pre-install");
				if (failure != null)
				{
					// A concurrent plugin install can register the same marketplace after the first check.
					// Fresh metadata alone cannot establish that a failed version refresh completed.
					if (command.SkipIfQueryMatches != null
						&& !versionDependentCondition
						&& (await CheckPreInstallConditionAsync(adapter, command.SkipIfQueryMatches, extension, installTarget, processOptions, cancellationToken)).Matches)
					{
						continue;
					}
					LogInstallFailure(extension, command, preInstallResult, failure);
					return failure;
				}
			}

			ToolExtensionCommandDeploySettings installCommand = update ? adapter.Update ?? adapter.Install : adapter.Install;
			CommandRunResult result = await RunCommandCandidatesAsync(adapter, installCommand.Arguments, extension, installTarget, processOptions, cancellationToken);
			ToolExtensionInstallResult? installFailure = CreateInstallFailure(adapter, result, installCommand, update ? "Update" : "Install");
			if (installFailure != null)
			{
				LogInstallFailure(extension, installCommand, result, installFailure);
				return installFailure;
			}

			ClearQueryCache();
			InstallationVerification verification = await VerifyInstalledExtensionAsync(adapter, extension, installTarget, cancellationToken);
			if (verification.Failure != null)
			{
				_logger.LogWarning("Tool Extension verification failed for {Host} {Kind} {Id}: {Message}", extension.Host, extension.Kind, extension.Id, verification.Failure.Message);
				return verification.Failure;
			}

			foreach (string legacyInstallTarget in legacyInstallTargets)
			{
				CommandRunResult cleanupResult = await RunCommandCandidatesAsync(adapter, adapter.Uninstall!.Arguments, extension, legacyInstallTarget, null, cancellationToken);
				ToolExtensionInstallResult? cleanupFailure = CreateInstallFailure(adapter, cleanupResult, adapter.Uninstall, "Legacy cleanup");
				if (cleanupFailure != null)
				{
					ToolExtensionInstallResult migrationFailure = new ToolExtensionInstallResult(false, $"Installed current extension, but legacy cleanup failed: {cleanupFailure.Message}")
					{
						ExitCode = cleanupFailure.ExitCode,
						ErrorKind = cleanupFailure.ErrorKind,
					};
					LogInstallFailure(extension, adapter.Uninstall, cleanupResult, migrationFailure);
					return migrationFailure;
				}
			}

			_installStateStore.SetRecord(extension, new ToolExtensionInstallRecord
			{
				Version = verification.InstalledVersion ?? extension.Version,
				SourceHash = TryGetSourceHash(extension, out string? sourceHash) ? sourceHash : null,
				InstalledAtUtc = DateTimeOffset.UtcNow,
			});
			ClearQueryCache();
			return new ToolExtensionInstallResult(true, update ? "Updated." : "Installed.") { ExitCode = result.ProcessResult.ExitCode };
		}

		async Task<(bool Matches, ToolExtensionInstallResult? Failure)> CheckPreInstallConditionAsync(ToolExtensionHostAdapterDeploySettings adapter,
			ToolExtensionCommandDeploySettings query, ToolExtensionInfo extension, string? installTarget, ToolExtensionProcessOptions? processOptions, CancellationToken cancellationToken)
		{
			if (!TryExpandTemplate(adapter, query.IdTemplate, extension, installTarget, out string? expectedId, out string? errorMessage)
				|| String.IsNullOrWhiteSpace(expectedId))
			{
				return (false, new ToolExtensionInstallResult(false, errorMessage ?? "Pre-install check requires an expected identity.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration });
			}
			CommandRunResult result = await RunCommandCandidatesAsync(adapter, query.Arguments, extension, installTarget, processOptions, cancellationToken);
			ToolExtensionInstallResult? failure = CreateInstallFailure(adapter, result, query, "Pre-install check");
			if (failure != null)
			{
				LogInstallFailure(extension, query, result, failure);
				return (false, failure);
			}
			if (!TryParseInstalledExtensions(query, adapter, extension, installTarget, result.ProcessResult.StandardOutput,
				out IReadOnlyDictionary<string, string>? items, out errorMessage, out ToolboxTelemetryErrorKind errorKind, exactMatches: true))
			{
				return (false, new ToolExtensionInstallResult(false, $"{GetOperationName(query, "Pre-install check")}: {errorMessage}") { ErrorKind = errorKind });
			}
			if (!items!.ContainsKey(expectedId)
				&& String.Equals(adapter.SkillAgent, "codex", StringComparison.OrdinalIgnoreCase)
				&& String.Equals(query.Parser, "jsonArray", StringComparison.OrdinalIgnoreCase)
				&& String.Equals(query.ArrayProperty, "available", StringComparison.Ordinal))
			{
				// Codex excludes installed plugins from its available array.
				if (!TryParseJsonArray(query, adapter, extension, installTarget, result.ProcessResult.StandardOutput,
					out items, out errorMessage, out errorKind, exactMatches: true, arrayProperty: "installed"))
				{
					return (false, new ToolExtensionInstallResult(false, $"{GetOperationName(query, "Pre-install check")}: {errorMessage}") { ErrorKind = errorKind });
				}
			}
			if (items!.ContainsKey(expectedId))
			{
				return (true, null);
			}
			if (!String.Equals(adapter.SkillAgent, "github-copilot", StringComparison.OrdinalIgnoreCase)
				|| !String.Equals(query.Parser, "jsonArray", StringComparison.OrdinalIgnoreCase)
				|| !String.IsNullOrWhiteSpace(query.ArrayProperty)
				|| query.MatchProperties.Count != 1 || !query.MatchProperties.TryGetValue("source", out string? sourceTemplate))
			{
				return (false, null);
			}
			if (!TryExpandTemplate(adapter, sourceTemplate, extension, installTarget, out string? expectedSource, out errorMessage))
			{
				return (false, new ToolExtensionInstallResult(false, errorMessage ?? "Invalid marketplace source.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration });
			}
			if (expectedSource == null || !expectedSource.StartsWith("URL: ", StringComparison.Ordinal))
			{
				return (false, null);
			}

			using JsonDocument document = JsonDocument.Parse(result.ProcessResult.StandardOutput);
			string idProperty = String.IsNullOrWhiteSpace(query.IdProperty) ? "id" : query.IdProperty;
			foreach (JsonElement entry in document.RootElement.EnumerateArray())
			{
				if (entry.ValueKind != JsonValueKind.Object || !TryGetJsonPropertyText(entry, idProperty, out string? id)
					|| !String.Equals(id, expectedId, StringComparison.OrdinalIgnoreCase)
					|| !TryGetJsonPropertyText(entry, "source", out string? source) || source == null
					|| !source.StartsWith("Local: ", StringComparison.Ordinal))
				{
					continue;
				}

				string directory = source["Local: ".Length..].Trim();
				if (!Path.IsPathFullyQualified(directory))
				{
					return (false, new ToolExtensionInstallResult(false, $"The registered Copilot marketplace {expectedId} has an invalid local path.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration });
				}
				ToolExtensionProcessResult origin = await _processRunner.RunAsync("git", new[] { "-C", directory, "remote", "get-url", "origin" }, cancellationToken);
				if (!origin.Started || origin.ExitCode != 0)
				{
					return (false, new ToolExtensionInstallResult(false, $"Cannot verify the registered Copilot marketplace {expectedId}. Check Git and the local marketplace checkout, then retry.")
					{
						ExitCode = origin.Started ? origin.ExitCode : null,
						ErrorKind = origin.Started ? ToolboxTelemetryErrorKind.ProcessFailed : ToolboxTelemetryErrorKind.MissingHost,
					});
				}
				if (!String.Equals(origin.StandardOutput.Trim(), expectedSource["URL: ".Length..], StringComparison.Ordinal))
				{
					return (false, new ToolExtensionInstallResult(false, $"The registered Copilot marketplace {expectedId} has a different Git origin. Review its marketplace registration before retrying.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration });
				}
				return (true, null);
			}
			return (false, null);
		}

		async Task<InstallationVerification> VerifyInstalledExtensionAsync(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, CancellationToken cancellationToken)
		{
			if (adapter.Query == null)
			{
				return new InstallationVerification(null, null);
			}
			if (!TryCreateQueryIds(adapter, extension, installTarget, out IReadOnlyList<string>? queryIds, out string? errorMessage) || queryIds!.Count == 0)
			{
				return new InstallationVerification(new ToolExtensionInstallResult(false, $"Installation verification failed: {errorMessage ?? "No extension query id configured."}") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration }, null);
			}

			ConfiguredExtensionQueryResult queryResult = await QueryInstalledExtensionsWithTimeoutAsync(adapter, extension, installTarget, cancellationToken);
			if (queryResult.State != null)
			{
				return new InstallationVerification(new ToolExtensionInstallResult(false, $"Installation verification failed: {queryResult.State.Message}")
				{
					ExitCode = queryResult.ExitCode,
					ErrorKind = queryResult.ErrorKind,
				}, null);
			}
			if (!queryResult.InstalledExtensions.TryGetValue(queryIds[0], out string? installedVersion))
			{
				return new InstallationVerification(new ToolExtensionInstallResult(false, $"Installation verification failed: the host did not report {queryIds[0]} as installed.")
				{
					ExitCode = queryResult.ExitCode,
					ErrorKind = ToolboxTelemetryErrorKind.Unknown,
				}, null);
			}
			if (!IsInstalledVersionAccepted(adapter, extension.Version, installedVersion))
			{
				string reportedVersion = String.IsNullOrWhiteSpace(installedVersion) ? "unknown" : installedVersion;
				return new InstallationVerification(new ToolExtensionInstallResult(false, $"Installation verification failed: installed version {reportedVersion}, expected {extension.Version}.")
				{
					ExitCode = queryResult.ExitCode,
					ErrorKind = ToolboxTelemetryErrorKind.Unknown,
				}, installedVersion);
			}

			return new InstallationVerification(null, installedVersion);
		}

		static bool IsInstalledVersionAccepted(ToolExtensionHostAdapterDeploySettings adapter, string? expectedVersion, string installedVersion)
		{
			if (String.IsNullOrWhiteSpace(expectedVersion) || String.Equals(installedVersion, expectedVersion, StringComparison.OrdinalIgnoreCase))
			{
				return true;
			}
			return adapter.AcceptNewerVersions
				&& SemVer.TryParse(installedVersion, out SemVer installed)
				&& SemVer.TryParse(expectedVersion, out SemVer expected)
				&& installed >= expected;
		}

		public async Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			if (TryGetSkillAgent(extension, out string skillAgent))
			{
				return await _skills!.UninstallAsync(extension, skillAgent, cancellationToken);
			}
			if (!TryGetAdapter(extension, out ToolExtensionHostAdapterDeploySettings? adapter))
			{
				return new ToolExtensionInstallResult(false, "No configured host adapter.") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost };
			}
			if (adapter.Uninstall == null)
			{
				return new ToolExtensionInstallResult(false, "No uninstall command configured.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}
			if (!TryCreateInstallTarget(adapter, extension, out string? installTarget, out string? errorMessage))
			{
				return new ToolExtensionInstallResult(false, errorMessage ?? "Invalid extension target.") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}

			IReadOnlyList<string> uninstallTargets = new[] { installTarget! };
			if (adapter.Query != null && adapter.Query.AlternateIdTemplates.Count > 0)
			{
				IReadOnlyList<InstalledExtensionMatch> installedMatches = await GetInstalledExtensionMatchesAsync(adapter, extension, installTarget, cancellationToken);
				if (installedMatches.Count > 0)
				{
					uninstallTargets = installedMatches
						.Select(x => x.Id)
						.Distinct(StringComparer.OrdinalIgnoreCase)
						.ToArray();
				}
			}

			int? exitCode = null;
			foreach (string uninstallTarget in uninstallTargets)
			{
				CommandRunResult result = await RunCommandCandidatesAsync(adapter, adapter.Uninstall.Arguments, extension, uninstallTarget, null, cancellationToken);
				exitCode = result.Started ? result.ProcessResult.ExitCode : null;
				ToolExtensionInstallResult? uninstallFailure = CreateInstallFailure(adapter, result, adapter.Uninstall, "Uninstall");
				if (uninstallFailure != null)
				{
					ClearQueryCache();
					LogInstallFailure(extension, adapter.Uninstall, result, uninstallFailure);
					return uninstallFailure;
				}
			}

			_installStateStore.RemoveRecord(extension);
			ClearQueryCache();
			return new ToolExtensionInstallResult(true, "Uninstalled.") { ExitCode = exitCode };
		}

		void LogInstallFailure(ToolExtensionInfo extension, ToolExtensionCommandDeploySettings command, CommandRunResult result, ToolExtensionInstallResult failure)
		{
			string operationName = GetOperationName(command, "Install");
			_logger.LogWarning(
				"Tool Extension {OperationName} failed for {Host} {Kind} {Id}: {Message}",
				operationName,
				extension.Host,
				extension.Kind,
				extension.Id,
				failure.Message);

			if (!String.IsNullOrWhiteSpace(result.ProcessResult.StandardError))
			{
				_logger.LogWarning(
					"Tool Extension {OperationName} stderr for {Host} {Kind} {Id}: {StandardError}",
					operationName,
					extension.Host,
					extension.Kind,
					extension.Id,
					result.ProcessResult.StandardError.Trim());
			}

			if (!String.IsNullOrWhiteSpace(result.ProcessResult.StandardOutput))
			{
				_logger.LogWarning(
					"Tool Extension {OperationName} stdout for {Host} {Kind} {Id}: {StandardOutput}",
					operationName,
					extension.Host,
					extension.Kind,
					extension.Id,
					result.ProcessResult.StandardOutput.Trim());
			}
		}

		static ToolExtensionInstallResult? CreateInstallFailure(ToolExtensionHostAdapterDeploySettings adapter, CommandRunResult result, ToolExtensionCommandDeploySettings command, string fallbackName)
		{
			string operationName = GetOperationName(command, fallbackName);
			if (!String.IsNullOrWhiteSpace(result.ErrorMessage))
			{
				return new ToolExtensionInstallResult(false, $"{operationName}: {result.ErrorMessage}") { ErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration };
			}
			if (!result.Started)
			{
				string details = String.IsNullOrWhiteSpace(result.ProcessResult.StartErrorMessage) ? "." : $": {result.ProcessResult.StartErrorMessage.Trim()}";
				return new ToolExtensionInstallResult(false, $"{operationName}: host command was not found{details}") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost };
			}
			if (!IsSuccessExitCode(command, result.ProcessResult.ExitCode))
			{
				string details = GetProcessDetails(result.ProcessResult);
				string output = result.ProcessResult.StandardError + "\n" + result.ProcessResult.StandardOutput;
				if (String.Equals(adapter.SkillAgent, "codex", StringComparison.OrdinalIgnoreCase)
					&& output.Contains("failed to back up plugin cache entry", StringComparison.OrdinalIgnoreCase)
					&& output.Contains("(os error 5)", StringComparison.OrdinalIgnoreCase))
				{
					details += " The Codex plugin cache may still be in use. Save your work, fully close Codex, then retry in Toolbox.";
				}
				return new ToolExtensionInstallResult(false, $"{operationName} failed with exit code {result.ProcessResult.ExitCode}{details}")
				{
					ExitCode = result.ProcessResult.ExitCode,
					ErrorKind = ToolboxTelemetryErrorKind.ProcessFailed,
				};
			}
			return null;
		}

		static string GetOperationName(ToolExtensionCommandDeploySettings command, string fallbackName)
			=> String.IsNullOrWhiteSpace(command.Name) ? fallbackName : command.Name;

		static bool IsSuccessExitCode(ToolExtensionCommandDeploySettings command, int exitCode)
			=> command.SuccessExitCodes.Count == 0
				? exitCode == 0
				: command.SuccessExitCodes.Contains(exitCode);

		static string GetProcessDetails(ToolExtensionProcessResult result)
		{
			string details = !String.IsNullOrWhiteSpace(result.StandardError) ? result.StandardError.Trim() : result.StandardOutput.Trim();
			if (String.IsNullOrWhiteSpace(details))
			{
				return ".";
			}
			string firstLine = details.Split(new[] { "\r\n", "\n" }, StringSplitOptions.None)[0].Trim();
			return $": {firstLine}";
		}

		bool TryGetSkillAgent(ToolExtensionInfo extension, out string agent)
		{
			ToolExtensionHostAdapterDeploySettings? adapter = _hosts.FirstOrDefault(host => host.Matches(extension.Host))?.Adapter;
			agent = adapter?.SkillAgent ?? String.Empty;
			return _skills != null && GhSkillToolExtensionOperations.IsAgent(agent)
				&& String.Equals(extension.Kind, GhSkillToolExtensionOperations.Kind, StringComparison.OrdinalIgnoreCase)
				&& adapter!.SupportedKinds.Any(kind => String.Equals(kind, extension.Kind, StringComparison.OrdinalIgnoreCase));
		}

		bool TryGetAdapter(ToolExtensionInfo extension, out ToolExtensionHostAdapterDeploySettings adapter)
		{
			adapter = null!;
			ToolExtensionHostInfo? hostInfo = _hosts.FirstOrDefault(x => x.Matches(extension.Host));
			if (hostInfo?.Adapter == null || !String.Equals(hostInfo.Adapter.Type, "command", StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}
			if (!hostInfo.Adapter.SupportedKinds.Any(kind => String.Equals(kind, extension.Kind, StringComparison.OrdinalIgnoreCase)))
			{
				return false;
			}

			adapter = hostInfo.Adapter;
			return true;
		}

		static ToolExtensionInstallTargetDeploySettings? GetInstallTarget(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension)
			=> adapter.InstallTargets.FirstOrDefault(x => String.Equals(x.Kind, extension.Kind, StringComparison.OrdinalIgnoreCase));

		static bool TryCreateInstallTarget(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, out string? installTarget, out string? errorMessage)
		{
			installTarget = null;

			ToolExtensionInstallTargetDeploySettings? target = GetInstallTarget(adapter, extension);
			if (target == null || String.IsNullOrWhiteSpace(target.Template))
			{
				errorMessage = $"No install target configured for {extension.Kind}.";
				return false;
			}

			return TryExpandTemplate(adapter, target.Template, extension, null, out installTarget, out errorMessage);
		}

		static bool TryCreateQueryIds(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, out IReadOnlyList<string>? queryIds, out string? errorMessage)
		{
			queryIds = null;
			if (adapter.Query == null)
			{
				errorMessage = "No query command configured.";
				return false;
			}

			List<string> ids = new List<string>();
			if (!TryAddQueryId(adapter, extension, installTarget, String.IsNullOrWhiteSpace(adapter.Query.IdTemplate) ? "$(id)" : adapter.Query.IdTemplate, ids, out errorMessage))
			{
				return false;
			}
			foreach (string template in adapter.Query.AlternateIdTemplates)
			{
				if (!TryAddQueryId(adapter, extension, installTarget, template, ids, out errorMessage))
				{
					return false;
				}
			}

			queryIds = ids;
			return true;
		}

		async Task<IReadOnlyList<InstalledExtensionMatch>> GetInstalledExtensionMatchesAsync(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, CancellationToken cancellationToken)
		{
			if (adapter.Query == null || !TryCreateQueryIds(adapter, extension, installTarget, out IReadOnlyList<string>? queryIds, out _))
			{
				return Array.Empty<InstalledExtensionMatch>();
			}

			ConfiguredExtensionQueryResult queryResult = await QueryInstalledExtensionsCachedAsync(adapter, extension, installTarget, cancellationToken);
			return queryResult.State == null
				? FindInstalledExtensionMatches(queryIds!, queryResult.InstalledExtensions)
				: Array.Empty<InstalledExtensionMatch>();
		}

		static IReadOnlyList<InstalledExtensionMatch> FindInstalledExtensionMatches(IReadOnlyList<string> queryIds, IReadOnlyDictionary<string, string> installedExtensions)
		{
			List<InstalledExtensionMatch> matches = new List<InstalledExtensionMatch>();
			for (int idx = 0; idx < queryIds.Count; idx++)
			{
				string queryId = queryIds[idx];
				if (installedExtensions.TryGetValue(queryId, out string? installedVersion))
				{
					matches.Add(new InstalledExtensionMatch(queryId, installedVersion, idx > 0));
				}
			}
			return matches;
		}

		static bool TryAddQueryId(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, string template, List<string> ids, out string? errorMessage)
		{
			errorMessage = null;
			if (String.IsNullOrWhiteSpace(template))
			{
				return true;
			}
			if (!TryExpandTemplate(adapter, template, extension, installTarget, out string? queryId, out errorMessage))
			{
				return false;
			}
			if (!String.IsNullOrWhiteSpace(queryId) && !ids.Contains(queryId, StringComparer.OrdinalIgnoreCase))
			{
				ids.Add(queryId!);
			}
			return true;
		}

		async Task<ConfiguredExtensionQueryResult> QueryInstalledExtensionsCachedAsync(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			if (!TryCreateQueryCacheKey(adapter, extension, installTarget, out string? cacheKey, out string? errorMessage))
			{
				return new ConfiguredExtensionQueryResult(
					new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase),
					ToolExtensionState.Unknown(errorMessage ?? "Query cache key could not be created."),
					ToolboxTelemetryErrorKind.InvalidConfiguration,
					null);
			}

			string queryCacheKey = cacheKey!;
			CachedQueryTask? cachedQuery;
			lock (_queryCacheLockObject)
			{
				DateTimeOffset now = DateTimeOffset.UtcNow;
				if (!_queryCache.TryGetValue(queryCacheKey, out cachedQuery) || (cachedQuery.QueryTask.IsCompleted && now - cachedQuery.CreatedAtUtc > _queryCacheDuration))
				{
					cachedQuery = new CachedQueryTask(now, QueryInstalledExtensionsWithTimeoutAsync(adapter, extension, installTarget, CancellationToken.None));
					_queryCache[queryCacheKey] = cachedQuery;
				}
			}

			return await cachedQuery.QueryTask.WaitAsync(cancellationToken);
		}

		async Task<ConfiguredExtensionQueryResult> QueryInstalledExtensionsWithTimeoutAsync(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, CancellationToken cancellationToken)
		{
			using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeoutSource.CancelAfter(_queryTimeout);
			try
			{
				return await QueryInstalledExtensionsAsync(adapter, extension, installTarget, timeoutSource.Token);
			}
			catch (OperationCanceledException) when (timeoutSource.IsCancellationRequested && !cancellationToken.IsCancellationRequested)
			{
				return new ConfiguredExtensionQueryResult(
					new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase),
					ToolExtensionState.Unknown("Host query timed out."),
					ToolboxTelemetryErrorKind.Timeout,
					null);
			}
		}

		async Task<ConfiguredExtensionQueryResult> QueryInstalledExtensionsAsync(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, CancellationToken cancellationToken)
		{
			CommandRunResult result = await RunCommandCandidatesAsync(adapter, adapter.Query!.Arguments, extension, installTarget, null, cancellationToken);
			if (!String.IsNullOrWhiteSpace(result.ErrorMessage))
			{
				string operationName = GetOperationName(adapter.Query, "Query");
				return new ConfiguredExtensionQueryResult(
					new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase),
					ToolExtensionState.Unknown($"{operationName}: {result.ErrorMessage}"),
					ToolboxTelemetryErrorKind.InvalidConfiguration,
					null);
			}
			if (!result.Started)
			{
				string details = String.IsNullOrWhiteSpace(result.ProcessResult.StartErrorMessage) ? "." : $": {result.ProcessResult.StartErrorMessage.Trim()}";
				return new ConfiguredExtensionQueryResult(
					new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase),
					ToolExtensionState.ProviderMissing($"Host command was not found{details}"),
					ToolboxTelemetryErrorKind.MissingHost,
					null);
			}
			if (!IsSuccessExitCode(adapter.Query, result.ProcessResult.ExitCode))
			{
				string operationName = GetOperationName(adapter.Query, "Query");
				string error = $"{operationName} failed with exit code {result.ProcessResult.ExitCode}{GetProcessDetails(result.ProcessResult)}";
				_logger.LogWarning("Tool Extension query failed: {Message}", error);
				return new ConfiguredExtensionQueryResult(
					new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase),
					ToolExtensionState.Unknown(error),
					ToolboxTelemetryErrorKind.ProcessFailed,
					result.ProcessResult.ExitCode);
			}

			if (!TryParseInstalledExtensions(adapter.Query, adapter, extension, installTarget, result.ProcessResult.StandardOutput, out IReadOnlyDictionary<string, string>? installedExtensions, out string? errorMessage, out ToolboxTelemetryErrorKind errorKind))
			{
				return new ConfiguredExtensionQueryResult(
					new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase),
					ToolExtensionState.Unknown(errorMessage ?? "Query output could not be parsed."),
					errorKind,
					result.ProcessResult.ExitCode);
			}

			return new ConfiguredExtensionQueryResult(installedExtensions!, null, ToolboxTelemetryErrorKind.None, result.ProcessResult.ExitCode);
		}

		static bool TryCreateQueryCacheKey(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, out string? cacheKey, out string? errorMessage)
		{
			cacheKey = null;
			errorMessage = null;
			if (adapter.Query == null)
			{
				errorMessage = "No query command configured.";
				return false;
			}

			List<string> parts = new List<string>
			{
				extension.Host,
				extension.Kind,
				extension.Profile ?? String.Empty,
				adapter.Query.Parser,
				adapter.Query.ArrayProperty,
				adapter.Query.EmptyArrayFallbackProperty,
				adapter.Query.IdProperty,
				adapter.Query.IdIncludesVersion.ToString(),
				adapter.Query.VersionProperty,
				adapter.Query.IdTemplate,
				String.Join("\u001f", adapter.Query.AlternateIdTemplates),
			};
			if (!TryGetWorkingDirectory(adapter, extension, installTarget, out string? workingDirectory, out errorMessage))
			{
				return false;
			}
			parts.Add(workingDirectory ?? String.Empty);
			foreach (KeyValuePair<string, string> pair in adapter.Query.MatchProperties.OrderBy(x => x.Key, StringComparer.OrdinalIgnoreCase))
			{
				if (!TryExpandTemplate(adapter, pair.Value, extension, installTarget, out string? value, out errorMessage))
				{
					return false;
				}
				parts.Add(pair.Key);
				parts.Add(value!);
			}

			foreach (ToolExtensionCommandCandidateDeploySettings command in adapter.Commands.Where(IsCurrentPlatform))
			{
				if (String.IsNullOrWhiteSpace(command.FileName))
				{
					continue;
				}

				List<string> arguments = new List<string>();
				if (!TryExpandArguments(adapter, command.Arguments, extension, installTarget, arguments, out errorMessage)
					|| !TryExpandArguments(adapter, adapter.Query.Arguments, extension, installTarget, arguments, out errorMessage))
				{
					return false;
				}
				if (!String.IsNullOrWhiteSpace(extension.Profile) && !TryExpandArguments(adapter, adapter.ProfileArguments, extension, installTarget, arguments, out errorMessage))
				{
					return false;
				}

				parts.Add(command.FileName);
				parts.AddRange(arguments);
			}

			cacheKey = String.Join("\n", parts);
			return true;
		}

		void ClearQueryCache()
		{
			lock (_queryCacheLockObject)
			{
				_queryCache.Clear();
			}
		}

		async Task<CommandRunResult> RunCommandCandidatesAsync(ToolExtensionHostAdapterDeploySettings adapter, IReadOnlyList<string> operationArguments, ToolExtensionInfo extension, string? installTarget, ToolExtensionProcessOptions? processOptions, CancellationToken cancellationToken)
		{
			if (!TryGetWorkingDirectory(adapter, extension, installTarget, out string? workingDirectory, out string? directoryError))
			{
				return new CommandRunResult(false, new ToolExtensionProcessResult(-1, false, null), directoryError);
			}
			bool anyCommandStarted = false;
			string? lastStartErrorMessage = null;
			string? argumentValidationError = null;
			foreach (ToolExtensionCommandCandidateDeploySettings command in adapter.Commands.Where(IsCurrentPlatform))
			{
				if (String.IsNullOrWhiteSpace(command.FileName))
				{
					continue;
				}

				List<string> arguments = new List<string>();
				if (!TryExpandArguments(adapter, command.Arguments, extension, installTarget, arguments, out string? errorMessage)
					|| !TryExpandArguments(adapter, operationArguments, extension, installTarget, arguments, out errorMessage))
				{
					return new CommandRunResult(false, new ToolExtensionProcessResult(-1, false, null), errorMessage ?? "Command arguments could not be expanded.");
				}
				if (!String.IsNullOrWhiteSpace(extension.Profile) && !TryExpandArguments(adapter, adapter.ProfileArguments, extension, installTarget, arguments, out errorMessage))
				{
					return new CommandRunResult(false, new ToolExtensionProcessResult(-1, false, null), errorMessage ?? "Profile arguments could not be expanded.");
				}
				if (IsWindowsCommandShell(command.FileName) && arguments.Any(ToolExtensionProcessRunner.ContainsCommandShellMetacharacter))
				{
					argumentValidationError = "Command arguments contain characters that are unsafe for cmd.exe.";
					lastStartErrorMessage = argumentValidationError;
					continue;
				}

				ToolExtensionProcessResult result = workingDirectory == null && processOptions == null
					? await _processRunner.RunAsync(command.FileName, arguments, command.UseNativeBatchArgumentQuoting, cancellationToken)
					: await _processRunner.RunAsync(command.FileName, arguments, (processOptions ?? new ToolExtensionProcessOptions()) with
					{
						WorkingDirectory = workingDirectory,
						UseNativeBatchArgumentQuoting = command.UseNativeBatchArgumentQuoting,
					}, cancellationToken);
				if (!result.Started)
				{
					lastStartErrorMessage = result.StartErrorMessage;
					continue;
				}

				anyCommandStarted = true;
				return new CommandRunResult(true, result);
			}

			return new CommandRunResult(anyCommandStarted, new ToolExtensionProcessResult(-1, false, lastStartErrorMessage ?? "Host command was not found."), argumentValidationError);
		}

		static bool TryGetWorkingDirectory(ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, out string? directory, out string? errorMessage)
		{
			directory = null;
			errorMessage = null;
			if (String.IsNullOrWhiteSpace(adapter.WorkingDirectory))
			{
				return true;
			}
			if (!TryExpandTemplate(adapter, adapter.WorkingDirectory, extension, installTarget, out directory, out errorMessage))
			{
				return false;
			}
			if (!Path.IsPathFullyQualified(directory!) || !Directory.Exists(directory))
			{
				errorMessage = "The configured host working directory must be an existing absolute directory.";
				return false;
			}
			return true;
		}

		static bool TryExpandArguments(ToolExtensionHostAdapterDeploySettings adapter, IReadOnlyList<string> templates, ToolExtensionInfo extension, string? installTarget, List<string> arguments, out string? errorMessage)
		{
			errorMessage = null;
			foreach (string template in templates)
			{
				if (!TryExpandTemplate(adapter, template, extension, installTarget, out string? value, out errorMessage))
				{
					return false;
				}
				arguments.Add(value!);
			}
			return true;
		}

		static bool TryExpandTemplate(ToolExtensionHostAdapterDeploySettings adapter, string template, ToolExtensionInfo extension, string? installTarget, out string? value, out string? errorMessage)
		{
			value = template;
			errorMessage = null;

			string? sourcePath = null;
			if (template.Contains("$(sourcePath)", StringComparison.Ordinal))
			{
				if (!TryResolveSourcePath(extension, out FileReference? sourceFile, out errorMessage))
				{
					return false;
				}
				sourcePath = sourceFile!.FullName;
			}

			Dictionary<string, string> tokens = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			foreach (KeyValuePair<string, string> pair in adapter.Parameters)
			{
				tokens[pair.Key] = pair.Value ?? String.Empty;
			}
			foreach (KeyValuePair<string, string> pair in extension.Parameters)
			{
				if (adapter.AllowedParameters.Any(x => String.Equals(x, pair.Key, StringComparison.OrdinalIgnoreCase)))
				{
					tokens[pair.Key] = pair.Value ?? String.Empty;
				}
			}

			tokens["host"] = extension.Host;
			tokens["kind"] = extension.Kind;
			tokens["id"] = extension.Id;
			tokens["version"] = extension.Version ?? String.Empty;
			tokens["idAndVersion"] = String.IsNullOrWhiteSpace(extension.Version) ? extension.Id : $"{extension.Id}@{extension.Version}";
			tokens["profile"] = extension.Profile ?? String.Empty;
			tokens["sourcePath"] = sourcePath ?? String.Empty;
			tokens["installTarget"] = installTarget ?? String.Empty;
			tokens["userProfile"] = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);

			value = Regex.Replace(template, @"\$\(([A-Za-z0-9_]+)\)", match =>
			{
				string key = match.Groups[1].Value;
				return tokens.TryGetValue(key, out string? replacement) ? replacement : match.Value;
			});

			Match unknownToken = Regex.Match(value, @"\$\(([A-Za-z0-9_]+)\)");
			if (unknownToken.Success)
			{
				errorMessage = $"Unknown command token {unknownToken.Value}.";
				return false;
			}

			return true;
		}

		static bool TryResolveSourcePath(ToolExtensionInfo extension, out FileReference? sourceFile, out string? errorMessage)
		{
			sourceFile = null;
			errorMessage = null;
			if (String.IsNullOrWhiteSpace(extension.SourcePath))
			{
				errorMessage = "sourcePath is required.";
				return false;
			}
			if (Path.IsPathRooted(extension.SourcePath))
			{
				errorMessage = "sourcePath must be relative to the tool directory.";
				return false;
			}
			if (extension.ToolDir == null)
			{
				errorMessage = "sourcePath requires a local tool directory.";
				return false;
			}

			try
			{
				sourceFile = FileReference.Combine(extension.ToolDir, extension.SourcePath);
				if (!sourceFile.IsUnderDirectory(extension.ToolDir))
				{
					errorMessage = "sourcePath must stay inside the tool directory.";
					return false;
				}
				if (!FileReference.Exists(sourceFile))
				{
					errorMessage = "source file was not found.";
					return false;
				}
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException || ex is UnauthorizedAccessException)
			{
				sourceFile = null;
				errorMessage = "sourcePath is invalid.";
				return false;
			}

			return true;
		}

		static bool TryGetSourceHash(ToolExtensionInfo extension, out string? hash)
		{
			hash = null;
			if (String.IsNullOrWhiteSpace(extension.SourcePath) || Path.IsPathRooted(extension.SourcePath))
			{
				return false;
			}
			if (extension.ToolDir == null)
			{
				return false;
			}

			try
			{
				FileReference sourceFile = FileReference.Combine(extension.ToolDir, extension.SourcePath);
				if (!sourceFile.IsUnderDirectory(extension.ToolDir) || !FileReference.Exists(sourceFile))
				{
					return false;
				}

				hash = Convert.ToHexString(SHA256.HashData(FileReference.ReadAllBytes(sourceFile))).ToUpperInvariant();
				return true;
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException || ex is UnauthorizedAccessException)
			{
				hash = null;
				return false;
			}
		}

		static bool TryParseInstalledExtensions(ToolExtensionCommandDeploySettings query, ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, string output, out IReadOnlyDictionary<string, string>? installedExtensions, out string? errorMessage, out ToolboxTelemetryErrorKind errorKind, bool exactMatches = false)
		{
			installedExtensions = null;
			errorMessage = null;

			if (String.Equals(query.Parser, "idVersionLines", StringComparison.OrdinalIgnoreCase))
			{
				installedExtensions = ParseIdVersionLines(output);
				errorKind = ToolboxTelemetryErrorKind.None;
				return true;
			}
			if (String.Equals(query.Parser, "jsonArray", StringComparison.OrdinalIgnoreCase))
			{
				return TryParseJsonArray(query, adapter, extension, installTarget, output, out installedExtensions, out errorMessage, out errorKind, exactMatches);
			}

			errorMessage = $"Unsupported query parser {query.Parser}.";
			errorKind = ToolboxTelemetryErrorKind.InvalidConfiguration;
			return false;
		}

		static Dictionary<string, string> ParseIdVersionLines(string output)
		{
			Dictionary<string, string> installedExtensions = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			foreach (string line in output.Split(new[] { "\r\n", "\n" }, StringSplitOptions.RemoveEmptyEntries))
			{
				string trimmedLine = line.Trim();
				int separatorIdx = trimmedLine.LastIndexOf('@');
				if (separatorIdx <= 0 || separatorIdx == trimmedLine.Length - 1)
				{
					continue;
				}

				installedExtensions[trimmedLine.Substring(0, separatorIdx)] = trimmedLine.Substring(separatorIdx + 1);
			}
			return installedExtensions;
		}

		static bool TryParseJsonArray(ToolExtensionCommandDeploySettings query, ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, string output, out IReadOnlyDictionary<string, string>? installedExtensions, out string? errorMessage, out ToolboxTelemetryErrorKind errorKind, bool exactMatches, string? arrayProperty = null)
		{
			arrayProperty ??= query.ArrayProperty;
			Dictionary<string, string> items = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			installedExtensions = items;
			errorMessage = null;
			errorKind = ToolboxTelemetryErrorKind.Unknown;

			JsonDocument document;
			try
			{
				document = JsonDocument.Parse(output);
			}
			catch (JsonException ex)
			{
				errorMessage = $"Query output is not valid JSON: {ex.Message}";
				return false;
			}

			using (document)
			{
				JsonElement entries = document.RootElement;
				if (!String.IsNullOrWhiteSpace(arrayProperty))
				{
					if (entries.ValueKind != JsonValueKind.Object || !entries.TryGetProperty(arrayProperty, out entries))
					{
						JsonElement root = document.RootElement;
						if (root.ValueKind == JsonValueKind.Object && !String.IsNullOrWhiteSpace(query.EmptyArrayFallbackProperty)
							&& (!root.TryGetProperty(query.EmptyArrayFallbackProperty, out JsonElement fallback)
								|| (fallback.ValueKind == JsonValueKind.Array && fallback.GetArrayLength() == 0)))
						{
							errorKind = ToolboxTelemetryErrorKind.None;
							return true;
						}
						errorMessage = $"Query output JSON did not contain array property '{arrayProperty}'.";
						return false;
					}
				}
				if (entries.ValueKind != JsonValueKind.Array)
				{
					errorMessage = "Query output JSON root must be an array.";
					return false;
				}

				int matchedObjectCount = 0;
				int missingIdCount = 0;
				int objectCount = 0;
				Dictionary<string, int> missingMatchPropertyCounts = query.MatchProperties.Keys.ToDictionary(x => x, _ => 0, StringComparer.OrdinalIgnoreCase);
				foreach (JsonElement element in entries.EnumerateArray())
				{
					if (element.ValueKind != JsonValueKind.Object)
					{
						continue;
					}
					objectCount++;
					foreach (string propertyName in query.MatchProperties.Keys)
					{
						if (!TryGetJsonPropertyText(element, propertyName, out _))
						{
							missingMatchPropertyCounts[propertyName]++;
						}
					}
					if (!MatchesQueryProperties(query, adapter, extension, installTarget, element, out errorMessage, exactMatches))
					{
						if (errorMessage != null)
						{
							errorKind = ToolboxTelemetryErrorKind.InvalidConfiguration;
							return false;
						}
						continue;
					}

					matchedObjectCount++;
					string idProperty = String.IsNullOrWhiteSpace(query.IdProperty) ? "id" : query.IdProperty;
					if (!TryGetJsonPropertyText(element, idProperty, out string? id, allowPackageOptions: query.IdIncludesVersion) || String.IsNullOrWhiteSpace(id))
					{
						missingIdCount++;
						continue;
					}

					string version = String.Empty;
					if (!String.IsNullOrWhiteSpace(query.VersionProperty) && TryGetJsonPropertyText(element, query.VersionProperty, out string? parsedVersion))
					{
						version = parsedVersion ?? String.Empty;
					}
					if (query.IdIncludesVersion)
					{
						int separator = id!.LastIndexOf('@');
						if (separator > 0 && !id.Contains(':', StringComparison.Ordinal))
						{
							version = id[(separator + 1)..];
							id = id[..separator];
						}
					}
					items[id!] = version;
				}
				KeyValuePair<string, int> missingMatchProperty = missingMatchPropertyCounts.FirstOrDefault(x => objectCount > 0 && x.Value == objectCount);
				if (!String.IsNullOrWhiteSpace(missingMatchProperty.Key))
				{
					errorMessage = $"Query output objects did not contain match property '{missingMatchProperty.Key}'.";
					return false;
				}
				if (matchedObjectCount > 0 && matchedObjectCount == missingIdCount)
				{
					string idProperty = String.IsNullOrWhiteSpace(query.IdProperty) ? "id" : query.IdProperty;
					errorMessage = $"Query output objects did not contain id property '{idProperty}'.";
					return false;
				}
			}
			errorKind = ToolboxTelemetryErrorKind.None;
			return true;
		}

		static bool MatchesQueryProperties(ToolExtensionCommandDeploySettings query, ToolExtensionHostAdapterDeploySettings adapter, ToolExtensionInfo extension, string? installTarget, JsonElement element, out string? errorMessage, bool exactMatches)
		{
			errorMessage = null;
			foreach (KeyValuePair<string, string> pair in query.MatchProperties)
			{
				if (!TryExpandTemplate(adapter, pair.Value, extension, installTarget, out string? expectedValue, out errorMessage))
				{
					return false;
				}
				if (!TryGetJsonPropertyText(element, pair.Key, out string? actualValue)
					|| !String.Equals(actualValue, expectedValue, exactMatches ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase))
				{
					return false;
				}
			}
			return true;
		}

		static bool TryGetJsonPropertyText(JsonElement element, string propertyName, out string? value, bool allowPackageOptions = false)
		{
			value = null;
			foreach (JsonProperty property in element.EnumerateObject())
			{
				if (String.Equals(property.Name, propertyName, StringComparison.OrdinalIgnoreCase))
				{
					JsonElement text = property.Value;
					if (allowPackageOptions && text.ValueKind == JsonValueKind.Array)
					{
						if (text.GetArrayLength() != 2 || text[0].ValueKind != JsonValueKind.String || text[1].ValueKind != JsonValueKind.Object)
						{
							return false;
						}
						text = text[0];
					}
					value = text.ValueKind == JsonValueKind.String ? text.GetString() : text.ToString();
					return true;
				}
			}
			return false;
		}

		static bool IsCurrentPlatform(ToolExtensionCommandCandidateDeploySettings command)
		{
			if (String.IsNullOrWhiteSpace(command.Platform))
			{
				return true;
			}
			return (OperatingSystem.IsWindows() && String.Equals(command.Platform, "windows", StringComparison.OrdinalIgnoreCase))
				|| (OperatingSystem.IsMacOS() && String.Equals(command.Platform, "macos", StringComparison.OrdinalIgnoreCase))
				|| (OperatingSystem.IsLinux() && String.Equals(command.Platform, "linux", StringComparison.OrdinalIgnoreCase));
		}

		static bool IsWindowsCommandShell(string fileName)
		{
			string name = Path.GetFileName(fileName.Trim().Trim('"'));
			return name.Equals("cmd", StringComparison.OrdinalIgnoreCase) || name.Equals("cmd.exe", StringComparison.OrdinalIgnoreCase);
		}

		record class InstallationVerification(ToolExtensionInstallResult? Failure, string? InstalledVersion);

		record class CommandRunResult(bool Started, ToolExtensionProcessResult ProcessResult, string? ErrorMessage = null);

		record class ConfiguredExtensionQueryResult(IReadOnlyDictionary<string, string> InstalledExtensions, ToolExtensionState? State, ToolboxTelemetryErrorKind ErrorKind, int? ExitCode);

		record class InstalledExtensionMatch(string Id, string Version, bool IsAlternate);

		record class CachedQueryTask(DateTimeOffset CreatedAtUtc, Task<ConfiguredExtensionQueryResult> QueryTask);
	}
}
