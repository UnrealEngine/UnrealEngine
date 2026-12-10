// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		void RunTool(Item item)
		{
			ToolLaunchProfile? profile = GetDirectRunProfile(item);
			if (profile != null)
			{
				RunToolProfile(item, profile.Id);
			}
		}

		ToolLaunchProfile? GetDirectRunProfile(Item item)
		{
			IReadOnlyList<ToolLaunchProfile> profiles = GetToolProfiles(item);
			ToolLaunchProfileSelection? selection = _launchSettingsService.GetSelectedProfile(item.Id);
			return selection != null ? selection.Resolve(profiles) : profiles.Count == 1 ? profiles[0] : null;
		}

		void SelectToolProfile(Item item, ToolLaunchProfileId profileId)
		{
			ToolLaunchProfile? profile = ResolveRequestedProfile(GetToolProfiles(item), profileId);
			if (profile == null)
			{
				throw new InvalidOperationException("This launch profile is no longer available. Choose a current profile.");
			}

			_launchSettingsService.SetSelectedProfile(item.Id, ToolLaunchProfileSelection.FromProfile(profile));
			item.NotifyChanged();
		}

		bool RunToolProfile(Item item, ToolLaunchProfileId profileId)
			=> RunToolProfile(item, profileId, false, null, out _);

		// An MCP request refuses every command that starts msiexec directly. Every origin refuses msiexec forms that run a package.
		bool RunToolProfile(Item item, ToolLaunchProfileId profileId, bool forceTerminal, string? workingDirectory, out string? error, bool requestedByMcp = false)
		{
			error = "The tool or selected profile is no longer available, or an install/uninstall is in progress.";
			using ToolboxSentry.Operation? operation = _sentry.StartOperation("tool.launch");
			operation?.SetTag("tool.id", item.Id.ToString());
			PendingToolDeploymentInfo? pending = item._mainThreadState.Pending;
			if (pending != null && !pending.Failed)
			{
				operation?.SetOutcome("operation_pending", Sentry.SpanStatus.FailedPrecondition);
				_logger.LogInformation("Ignoring launch for {ToolId} while an install or uninstall operation is in progress", item.Id);
				return false;
			}

			Stopwatch stopwatch = Stopwatch.StartNew();
			CurrentToolDeploymentInfo? current = GetItemStateSnapshot(item).Current;
			if (!TryGetToolLaunchContext(item, out ToolLaunchContext? context, out error) || context?.Config.RunCommand == null)
			{
				operation?.SetOutcome("missing_profile_or_deployment", Sentry.SpanStatus.NotFound);
				RecordToolLaunch(item, current, success: false, GetElapsedMilliseconds(stopwatch), ToolboxTelemetryErrorKind.MissingFile);
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				return false;
			}

			IReadOnlyList<ToolLaunchProfile> profiles = CreateToolProfiles(item.Id, context);
			ToolLaunchProfile? profile = ResolveRequestedProfile(profiles, profileId);
			if (profile == null)
			{
				error = "The selected launch profile changed or is no longer available. Choose a current profile.";
				operation?.SetOutcome("missing_profile_or_deployment", Sentry.SpanStatus.NotFound);
				RecordToolLaunch(item, current, success: false, GetElapsedMilliseconds(stopwatch), ToolboxTelemetryErrorKind.MissingFile);
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				return false;
			}

			try
			{
				using (ToolboxSentry.Operation? handoff = _sentry.StartChild("process.handoff"))
				{
					try
					{
						bool useTerminal = forceTerminal || profile.Command.LaunchHelper == "terminal";
						if (profile.Command.LaunchHelper != null && profile.Command.LaunchHelper != "terminal")
						{
							throw new InvalidOperationException("The declared launch helper is not supported.");
						}
						IReadOnlyList<string> additionalArguments = _launchSettingsService.GetAdditionalArguments(item.Id);
						if (useTerminal && workingDirectory == null && String.IsNullOrEmpty(profile.Command.WorkingDirectory))
						{
							workingDirectory = _launchSettingsService.GetTerminalWorkingDirectory(item.Id, profile, profiles);
						}
						ToolCommand command = context.ExternalExecutablePath == null ? profile.Command
							: ResolveExternalLaunchCommand(context, profile.Command, useTerminal, workingDirectory);
						// The declared command is checked before either branch, and each branch checks its resolved executable again.
						ThrowIfCommandRunsMsiexec(command.FileName, null, (command.Arguments ?? Enumerable.Empty<string>()).Concat(additionalArguments), requestedByMcp, GetMsiexecRefusalMessage(context.ToolId), _logger);
						if (useTerminal)
						{
							DetachedLaunch terminal = CreateTerminalLaunch(command, context.ApplicationDirectory.FullName, workingDirectory, additionalArguments, AppContext.BaseDirectory, requestedByMcp, _logger, GetItemStateSnapshot(item).Name, context.CodexNpmPackageRoot,
								(context.Config.ExternalInstallation?.AdapterId ?? context.ToolId.ToString()) switch
								{
									"codex" => "escape-then-ctrl-d",
									// One Ctrl+C leaves Claude Code running and discards a typed draft. Ctrl+D exits only from an empty prompt.
									"claude-code" or "external-claude-code" => "ctrl-d",
									"copilot-cli" => "ctrl-d-then-ctrl-c",
									_ => "ctrl-c",
								}, nodeEntrypoint: context.RuntimeScriptPaths.FirstOrDefault(entry => String.Equals(entry.Value, command.FileName,
									OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal)).Key);
							if (context.ExternalExecutablePath == null && !context.ToolId.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
							{
								LaunchLeasedContext(context, new CapturedLaunch(terminal.Executable, terminal.Arguments, terminal.WorkingDirectory)
								{
									CreateNoWindow = false,
									EnvironmentOverrides = GetToolLaunchEnvironment(),
								});
							}
							else
							{
								_processRunner.Start(terminal);
							}
						}
						else
						{
							LaunchContextCommand(context, command, additionalArguments, requestedByMcp);
						}
						handoff?.SetOutcome(useTerminal ? "terminal_handoff_accepted" : "success");
					}
					catch (Exception ex)
					{
						FailSentryOperation(handoff, ex);
						throw;
					}
				}
				operation?.SetOutcome(forceTerminal || profile.Command.LaunchHelper == "terminal" ? "terminal_handoff_accepted" : "success");
				error = null;
				RecordToolLaunch(item, current, success: true, GetElapsedMilliseconds(stopwatch), ToolboxTelemetryErrorKind.None);
				return true;
			}
			catch (Exception ex)
			{
				// A refusal explains itself through its message and stays out of Sentry.
				bool refused = IsExpectedRefusal(ex);
				FailSentryOperation(operation, ex);
				CaptureOperationFailure(ex, "tool.launch");
				error = ex is ProcessStartException && (forceTerminal || profile.Command.LaunchHelper == "terminal")
					? "The terminal helper could not start. Check the Toolbox installation and command-line length." : ex.Message;
				_logger.LogWarning(ex, "Failed to launch tool {ToolId} profile: {Message}", item.Id, ex.Message);
				RecordToolLaunch(item, current, success: false, GetElapsedMilliseconds(stopwatch), refused ? ClassifyErrorKind(ex) : ToolboxTelemetryErrorKind.ProcessFailed, refused);
				_ = _telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
				return false;
			}
		}

		IReadOnlyList<ToolLaunchProfile> GetToolProfiles(Item item)
		{
			lock (_workerThreadLockObject)
			{
				if (_mainThreadProfileCache.TryGetValue(item.Id, out IReadOnlyList<ToolLaunchProfile>? cachedProfiles))
				{
					return cachedProfiles;
				}

				ToolLaunchContext? context = GetToolLaunchContext(item.Id, item._mainThreadState);
				if (context?.Config.RunCommand == null)
				{
					return Array.Empty<ToolLaunchProfile>();
				}
				IReadOnlyList<ToolLaunchProfile> profiles = CreateToolProfiles(item.Id, context);
				_mainThreadProfileCache[item.Id] = profiles;
				return profiles;
			}
		}

		IReadOnlyList<ToolLaunchProfile> CreateToolProfiles(ToolId toolId, ToolLaunchContext context)
		{
			lock (_workerThreadLockObject)
			{
				IReadOnlyList<ToolLaunchProfile> workspaceProfiles = Array.Empty<ToolLaunchProfile>();
				if (context.Config.RunCommand?.GetWorkspaceTemplate() != null
					&& _mainThreadWorkspaceProfiles.TryGetValue(toolId, out IReadOnlyList<ToolLaunchProfile>? generatedProfiles)
					&& generatedProfiles.All(profile => profile.Id.DeploymentId == context.Identity.DeploymentId && profile.Id.ExternalIdentity == context.Identity.ExternalIdentity))
				{
					workspaceProfiles = generatedProfiles;
				}

				return CreateToolDefinedProfiles(context, workspaceProfiles);
			}
		}

		WorkspaceProfileSnapshotResult CreateWorkspaceProfileSnapshot(ProjectContextSnapshot snapshot, CancellationToken cancellationToken)
		{
			Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> profiles = new Dictionary<ToolId, IReadOnlyList<ToolLaunchProfile>>();
			Dictionary<ToolId, ToolLaunchProfileId> identities = new Dictionary<ToolId, ToolLaunchProfileId>();
			if (_profileGenerator == null || snapshot.Contexts.Count == 0)
			{
				return new WorkspaceProfileSnapshotResult(profiles, identities, RequiresAuthoritativeRefresh: false);
			}

			bool requiresAuthoritativeRefresh = false;
			List<ProjectContext> locallyValidContexts = new List<ProjectContext>(snapshot.Contexts.Count);
			Dictionary<ProjectContextId, ProjectContext> contextsById = new Dictionary<ProjectContextId, ProjectContext>();
			foreach (ProjectContext context in snapshot.Contexts)
			{
				if (context.Availability == ProjectContextAvailability.Available && !File.Exists(context.ProjectFile))
				{
					requiresAuthoritativeRefresh = true;
					continue;
				}
				locallyValidContexts.Add(context);
				contextsById[context.Id] = context;
			}

			List<(ToolId Id, ToolLaunchContext Context, ToolCommand Template)> workspaceTools = new List<(ToolId, ToolLaunchContext, ToolCommand)>();
			lock (_workerThreadLockObject)
			{
				foreach (Item item in _items.Values)
				{
					ToolLaunchContext? context = GetToolLaunchContext(item.Id, item._state);
					if (context?.Config.RunCommand?.GetWorkspaceTemplate() is ToolCommand template)
					{
						workspaceTools.Add((item.Id, context, template));
					}
				}
			}

			foreach ((ToolId id, ToolLaunchContext launchContext, ToolCommand template) in workspaceTools)
			{
				cancellationToken.ThrowIfCancellationRequested();
				identities[id] = launchContext.Identity;
				List<ProjectContext> applicableContexts = new List<ProjectContext>(locallyValidContexts.Count);
				foreach (ProjectContext context in locallyValidContexts)
				{
					if (!WorkspaceProfileGenerator.HasResolvableContextProperties(template, context, out bool templateRequiresAuthoritativeRefresh))
					{
						requiresAuthoritativeRefresh |= templateRequiresAuthoritativeRefresh;
						continue;
					}
					if (!ReferencedContextPathsExist(template, context))
					{
						requiresAuthoritativeRefresh = true;
						continue;
					}
					applicableContexts.Add(context);
				}

				List<ToolLaunchProfile> locallyValidProfiles = new List<ToolLaunchProfile>();
				foreach (ToolLaunchProfile profile in GenerateWorkspaceProfiles(launchContext, template, applicableContexts))
				{
					ProjectContextId? contextId = profile.Id.ProjectContextId;
					if (contextId == null || !contextsById.ContainsKey(contextId))
					{
						continue;
					}

					if (IsLocallyLaunchableWorkspaceProfile(launchContext, template, profile.Command, out bool profileRequiresAuthoritativeRefresh))
					{
						locallyValidProfiles.Add(profile);
					}
					requiresAuthoritativeRefresh |= profileRequiresAuthoritativeRefresh;
				}
				profiles[id] = locallyValidProfiles;
			}
			return new WorkspaceProfileSnapshotResult(profiles, identities, requiresAuthoritativeRefresh);
		}

		static bool IsLocallyLaunchableWorkspaceProfile(ToolLaunchContext context, ToolCommand template, ToolCommand command, out bool requiresAuthoritativeRefresh)
		{
			requiresAuthoritativeRefresh = false;
			if (context.ExternalExecutablePath != null)
			{
				command = ExpandExternalCommand(command);
			}

			if (String.IsNullOrEmpty(command.FileName))
			{
				return false;
			}

			string effectiveWorkingDirectory;
			try
			{
				effectiveWorkingDirectory = ToolCommand.ResolveWorkingDirectory(context.ApplicationDirectory.FullName, command.WorkingDirectory);
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException)
			{
				return false;
			}

			if (!Directory.Exists(effectiveWorkingDirectory))
			{
				requiresAuthoritativeRefresh = ContainsProjectContextProperty(template.WorkingDirectory);
				return false;
			}

			string resolvedExecutable;
			try
			{
				resolvedExecutable = ToolCommand.ResolveExecutablePath(context.ApplicationDirectory.FullName, effectiveWorkingDirectory, command.FileName);
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException)
			{
				return false;
			}
			if (Path.IsPathFullyQualified(resolvedExecutable))
			{
				return File.Exists(resolvedExecutable);
			}
			return !Path.IsPathRooted(resolvedExecutable)
				&& resolvedExecutable.IndexOf(Path.DirectorySeparatorChar, StringComparison.Ordinal) < 0
				&& resolvedExecutable.IndexOf(Path.AltDirectorySeparatorChar, StringComparison.Ordinal) < 0;
		}

		static bool ReferencedContextPathsExist(ToolCommand template, ProjectContext context)
		{
			return ReferencedFileExists(template, context, "ProjectFile")
				&& ReferencedDirectoryExists(template, context, "WorkspaceRoot")
				&& ReferencedDirectoryExists(template, context, "ProjectDir")
				&& ReferencedDirectoryExists(template, context, "BranchDir");
		}

		static bool ReferencedFileExists(ToolCommand template, ProjectContext context, string propertyName)
		{
			return !ReferencesProjectContextProperty(template, propertyName)
				|| (TryGetUniqueContextProperty(context, propertyName, out string? value) && File.Exists(value));
		}

		static bool ReferencedDirectoryExists(ToolCommand template, ProjectContext context, string propertyName)
		{
			return !ReferencesProjectContextProperty(template, propertyName)
				|| (TryGetUniqueContextProperty(context, propertyName, out string? value) && Directory.Exists(value));
		}

		static bool TryGetUniqueContextProperty(ProjectContext context, string propertyName, out string? value)
		{
			value = null;
			foreach ((string key, string propertyValue) in context.Properties)
			{
				if (!String.Equals(key, propertyName, StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}
				if (value != null)
				{
					return false;
				}
				value = propertyValue;
			}
			return value != null;
		}

		static bool ReferencesProjectContextProperty(ToolCommand template, string propertyName)
		{
			string marker = "$(" + propertyName + ")";
			return (template.Name?.Contains(marker, StringComparison.OrdinalIgnoreCase) ?? false)
				|| (template.WorkingDirectory?.Contains(marker, StringComparison.OrdinalIgnoreCase) ?? false)
				|| (template.Arguments?.Any(argument => argument?.Contains(marker, StringComparison.OrdinalIgnoreCase) == true) ?? false);
		}

		static bool ContainsProjectContextProperty(string? value)
			=> value?.Contains("$(", StringComparison.Ordinal) == true;

		static bool WorkspaceProfileSnapshotsEqual(
			IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> left,
			IReadOnlyDictionary<ToolId, IReadOnlyList<ToolLaunchProfile>> right)
		{
			if (left.Count != right.Count)
			{
				return false;
			}

			foreach ((ToolId toolId, IReadOnlyList<ToolLaunchProfile> leftProfiles) in left)
			{
				if (!right.TryGetValue(toolId, out IReadOnlyList<ToolLaunchProfile>? rightProfiles)
					|| leftProfiles.Count != rightProfiles.Count)
				{
					return false;
				}

				for (int index = 0; index < leftProfiles.Count; index++)
				{
					if (!WorkspaceProfilesEqual(leftProfiles[index], rightProfiles[index]))
					{
						return false;
					}
				}
			}
			return true;
		}

		static bool WorkspaceProfilesEqual(ToolLaunchProfile left, ToolLaunchProfile right)
		{
			ProjectContextId? leftContextId = left.Id.ProjectContextId;
			ProjectContextId? rightContextId = right.Id.ProjectContextId;
			bool contextIdsEqual = leftContextId == rightContextId;
			return left.Id.DeploymentId == right.Id.DeploymentId
				&& left.Id.ExternalIdentity == right.Id.ExternalIdentity
				&& left.Id.ToolDefinedIndex == right.Id.ToolDefinedIndex
				&& contextIdsEqual
				&& String.Equals(left.Name, right.Name, StringComparison.Ordinal)
				&& String.Equals(left.Command.Name, right.Command.Name, StringComparison.Ordinal)
				&& String.Equals(left.Command.FileName, right.Command.FileName, StringComparison.Ordinal)
				&& String.Equals(left.Command.WorkingDirectory, right.Command.WorkingDirectory, StringComparison.Ordinal)
				&& String.Equals(left.Command.LaunchHelper, right.Command.LaunchHelper, StringComparison.Ordinal)
				&& ArgumentsEqual(left.Command.Arguments, right.Command.Arguments);
		}

		static bool ArgumentsEqual(IReadOnlyList<string>? left, IReadOnlyList<string>? right)
			=> left == null ? right == null : right != null && left.SequenceEqual(right, StringComparer.Ordinal);

		IReadOnlyList<ToolLaunchProfile> GenerateWorkspaceProfiles(ToolLaunchContext context, ToolCommand template, IReadOnlyList<ProjectContext> contexts)
		{
			return _profileGenerator!.GenerateProfiles(template, contexts)
				.Select(profile => new ToolLaunchProfile
				{
					Id = context.Identity with
					{
						ProjectContextId = profile.ContextId,
						CommandKey = context.ExternalExecutablePath == null ? null : ToolLaunchProfileSelection.GetCommandKey(profile.Command),
					},
					Name = profile.Command.Name ?? "Profile",
					Command = profile.Command
				})
				.ToList();
		}

		static IReadOnlyList<ToolLaunchProfile> CreateToolDefinedProfiles(ToolLaunchContext context, IReadOnlyList<ToolLaunchProfile> workspaceProfiles)
		{
			IReadOnlyList<ToolCommand> commands = context.Config.RunCommand!.GetProfiles();
			List<ToolLaunchProfile> profiles = new List<ToolLaunchProfile>(commands.Count + workspaceProfiles.Count);
			for (int index = 0; index < commands.Count; index++)
			{
				ToolCommand command = commands[index];
				// The workspace template expands in place to one profile per detected workspace
				if (command.WorkspaceTool)
				{
					profiles.AddRange(workspaceProfiles);
					continue;
				}
				profiles.Add(new ToolLaunchProfile
				{
					Id = context.Identity with
					{
						ToolDefinedIndex = index,
						CommandKey = context.ExternalExecutablePath == null ? null : ToolLaunchProfileSelection.GetCommandKey(command),
					},
					Name = command.Name ?? $"Profile {index + 1}",
					Command = command
				});
			}
			return profiles;
		}

		Task GetOrStartProjectContextInitialization()
		{
			lock (_workerThreadLockObject)
			{
				if (_projectContextRefreshStopping)
				{
					return Task.CompletedTask;
				}

				if (_projectContextInitializationTask == null)
				{
					TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
					_projectContextInitializationTask = completion.Task;
					_ = Task.Run(() => RunProjectContextInitializationAsync(completion));
				}
				return _projectContextInitializationTask;
			}
		}

		void StartProjectContextPreparation(bool startRefresh)
		{
			lock (_workerThreadLockObject)
			{
				if (_projectContextRefreshStopping || _projectContextRefreshCancellationSource.IsCancellationRequested)
				{
					return;
				}
				if (_projectContextPreparationTask != null && !_projectContextPreparationTask.IsCompleted)
				{
					if (startRefresh)
					{
						_projectContextPreparationRefreshRequested = true;
					}
					return;
				}

				_projectContextPreparationRefreshRequested = false;
				StartProjectContextPreparationLocked(startRefresh);
			}
		}

		void StartProjectContextPreparationLocked(bool startRefresh)
		{
			Task preparationTask = Task.Run(() => PrepareProjectContextsAsync(startRefresh));
			_projectContextPreparationTask = preparationTask;
			_ = preparationTask.ContinueWith(
				_ => StartPendingProjectContextPreparation(),
				CancellationToken.None,
				TaskContinuationOptions.ExecuteSynchronously,
				TaskScheduler.Default);
		}

		void StartPendingProjectContextPreparation()
		{
			lock (_workerThreadLockObject)
			{
				if (!_projectContextPreparationRefreshRequested
					|| _projectContextRefreshStopping
					|| _projectContextRefreshCancellationSource.IsCancellationRequested
					|| (_projectContextPreparationTask != null && !_projectContextPreparationTask.IsCompleted))
				{
					return;
				}

				_projectContextPreparationRefreshRequested = false;
				StartProjectContextPreparationLocked(startRefresh: true);
			}
		}

		async Task PrepareProjectContextsAsync(bool startRefresh)
		{
			try
			{
				bool refreshRequested = startRefresh;
				do
				{
					await GetOrStartProjectContextInitialization();
					bool applySnapshot = refreshRequested || !HasWorkspaceProfileSnapshotForInstalledWorkspaceTools();
					if (applySnapshot)
					{
						await InitializeProjectContextsAsync(refreshRequested, _projectContextRefreshCancellationSource.Token);
					}

					Task? refreshTask;
					lock (_workerThreadLockObject)
					{
						refreshTask = _projectContextRefreshTask;
					}
					if (refreshTask != null)
					{
						await refreshTask;
					}

					lock (_workerThreadLockObject)
					{
						refreshRequested = _projectContextPreparationRefreshRequested;
						_projectContextPreparationRefreshRequested = false;
					}
				}
				while (refreshRequested);
			}
			catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
			{
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Background project context initialization after workspace tool deployment failed: {Message}", ex.Message);
			}
		}

		async Task RunProjectContextInitializationAsync(TaskCompletionSource completion)
		{
			try
			{
				await InitializeProjectContextsAsync(startRefresh: true, _projectContextRefreshCancellationSource.Token);
				completion.TrySetResult();
			}
			catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
			{
				completion.TrySetCanceled(_projectContextRefreshCancellationSource.Token);
			}
			catch (Exception ex)
			{
				completion.TrySetException(ex);
			}
		}

		async Task InitializeProjectContextsAsync(bool startRefresh, CancellationToken cancellationToken)
		{
			if (_projectContextService == null)
			{
				return;
			}

			try
			{
				long generation;
				ProjectContextSnapshot expectedSnapshot;
				lock (_workerThreadLockObject)
				{
					generation = _projectContextRefreshGeneration;
					expectedSnapshot = _projectContextSnapshot;
				}

				ProjectContextSnapshot snapshot = await _projectContextService.GetSnapshotAsync(cancellationToken);
				bool profileRequiresAuthoritativeRefresh = ApplyProjectContextSnapshot(snapshot, "Loaded", cancellationToken, generation, expectedSnapshot, exposeRefreshStatus: false);
				if (startRefresh)
				{
					StartProjectContextRefresh(cancellationToken);
				}
				else if (profileRequiresAuthoritativeRefresh)
				{
					StartProjectContextRefreshIfNeeded(cancellationToken);
				}
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to load project contexts: {Message}", ex.Message);
			}
		}

		void StartProjectContextRefreshIfNeeded(CancellationToken cancellationToken)
		{
			bool requiresRefresh;
			lock (_workerThreadLockObject)
			{
				requiresRefresh = _projectContextSnapshotRequiresRefresh;
			}
			if (requiresRefresh)
			{
				StartProjectContextRefresh(cancellationToken);
			}
		}

		void StartProjectContextRefresh(CancellationToken cancellationToken)
		{
			lock (_workerThreadLockObject)
			{
				if (_projectContextRefreshStopping
					|| cancellationToken.IsCancellationRequested
					|| _projectContextRefreshCancellationSource.IsCancellationRequested
					|| _projectContextRefreshTask != null)
				{
					return;
				}

				TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				_projectContextRefreshTask = completion.Task;
				_ = RunProjectContextRefreshAsync(completion);
			}
		}

		async Task RunProjectContextRefreshAsync(TaskCompletionSource completion)
		{
			try
			{
				await RefreshProjectContextsCoreAsync(showProfileLoading: false, cancellationToken: _projectContextRefreshCancellationSource.Token);
				completion.TrySetResult();
			}
			catch (OperationCanceledException) when (_projectContextRefreshCancellationSource.IsCancellationRequested)
			{
				completion.TrySetCanceled(_projectContextRefreshCancellationSource.Token);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Background project context refresh failed: {Message}", ex.Message);
				completion.TrySetException(ex);
			}
			finally
			{
				lock (_workerThreadLockObject)
				{
					if (ReferenceEquals(_projectContextRefreshTask, completion.Task))
					{
						_projectContextRefreshTask = null;
					}
				}
			}
		}

		bool HasInstalledWorkspaceTool()
		{
			lock (_workerThreadLockObject)
			{
				return _items.Values.Any(item => GetToolLaunchContext(item.Id, item._state)?.Config.RunCommand?.GetWorkspaceTemplate() != null);
			}
		}

		bool HasWorkspaceProfileSnapshotForInstalledWorkspaceTools()
		{
			lock (_workerThreadLockObject)
			{
				foreach (Item item in _items.Values)
				{
					ToolLaunchContext? context = GetToolLaunchContext(item.Id, item._state);
					if (context?.Config.RunCommand?.GetWorkspaceTemplate() == null)
					{
						continue;
					}

					if (!_workspaceProfileIdentities.TryGetValue(item.Id, out ToolLaunchProfileId? identity)
						|| identity != context.Identity)
					{
						return false;
					}
				}

				return true;
			}
		}

		void ReplayWorkspaceProfilesFromCachedSnapshot(CancellationToken cancellationToken)
		{
			long generation;
			ProjectContextSnapshot cachedSnapshot;
			lock (_workerThreadLockObject)
			{
				generation = _projectContextRefreshGeneration;
				cachedSnapshot = _projectContextSnapshot;
			}

			ApplyProjectContextSnapshot(cachedSnapshot, "Replayed", cancellationToken, generation, cachedSnapshot, exposeRefreshStatus: false);
		}

		internal async Task RefreshProjectContextsAsync(CancellationToken cancellationToken)
		{
			await RefreshProjectContextsCoreAsync(showProfileLoading: true, cancellationToken: cancellationToken);
		}

		public Task RefreshWorkspaceProfilesAsync(CancellationToken cancellationToken)
			=> RefreshProjectContextsAsync(cancellationToken);

		async Task RefreshProjectContextsCoreAsync(bool showProfileLoading, CancellationToken cancellationToken)
		{
			bool trackProfileLoading;
			lock (_workerThreadLockObject)
			{
				trackProfileLoading = showProfileLoading || !_workspaceProfiles.Values.Any(profiles => profiles.Count > 0);
			}
			long generation = 0;
			try
			{
				if (trackProfileLoading)
				{
					BeginWorkspaceProfileRefresh();
				}

				lock (_workerThreadLockObject)
				{
					generation = ++_projectContextRefreshGeneration;
				}

				if (_projectContextService == null)
				{
					return;
				}

				ProjectContextSnapshot cachedSnapshot = await _projectContextService.GetSnapshotAsync(cancellationToken);
				if (!String.Equals(cachedSnapshot.ConfigurationKey, WorkspaceSnapshot.ConfigurationKey, StringComparison.Ordinal))
				{
					ApplyProjectContextSnapshot(cachedSnapshot, "Loaded", cancellationToken, generation);
				}
				ProjectContextSnapshot snapshot = await _projectContextService.RefreshAsync(cancellationToken);
				ApplyProjectContextSnapshot(snapshot, "Discovered", cancellationToken, generation, preserveCachedProfilesOnIncomplete: true);
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to refresh project contexts: {Message}", ex.Message);
				if (generation != 0)
				{
					MarkWorkspaceProfilesStale(generation, exposeRefreshStatus: true);
				}
			}
			finally
			{
				if (trackProfileLoading)
				{
					EndWorkspaceProfileRefresh();
				}
			}
		}

		void MarkWorkspaceProfilesStale(long generation, bool exposeRefreshStatus)
		{
			lock (_workerThreadLockObject)
			{
				if (exposeRefreshStatus && generation == _projectContextRefreshGeneration)
				{
					_hasStaleWorkspaceProfiles = true;
				}
			}
		}

		void BeginWorkspaceProfileRefresh()
		{
			bool notify;
			lock (_workerThreadLockObject)
			{
				notify = _workspaceProfileRefreshCount == 0;
				_workspaceProfileRefreshCount++;
				if (notify)
				{
					_workspaceProfileLoadingStartedAt = DateTimeOffset.UtcNow;
				}
			}

			if (notify)
			{
				NotifyWorkspaceProfileLoadingChanged();
			}
		}

		void EndWorkspaceProfileRefresh()
		{
			bool notify;
			lock (_workerThreadLockObject)
			{
				if (_workspaceProfileRefreshCount == 0)
				{
					return;
				}
				_workspaceProfileRefreshCount--;
				notify = _workspaceProfileRefreshCount == 0;
				if (notify)
				{
					_workspaceProfileLoadingStartedAt = null;
				}
			}

			if (notify)
			{
				NotifyWorkspaceProfileLoadingChanged();
			}
		}

		void NotifyWorkspaceProfileLoadingChanged()
		{
			Delegate[] handlers = OnWorkspaceProfileLoadingChanged?.GetInvocationList() ?? Array.Empty<Delegate>();
			foreach (Delegate handler in handlers)
			{
				try
				{
					((Action)handler)();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Workspace profile loading notification failed: {Message}", ex.Message);
				}
			}
		}

		bool ApplyProjectContextSnapshot(ProjectContextSnapshot snapshot, string operation, CancellationToken cancellationToken, long? generation = null, ProjectContextSnapshot? expectedSnapshot = null, bool preserveCachedProfilesOnIncomplete = false, bool exposeRefreshStatus = true)
		{
			ProjectContextSnapshot cachedSnapshot;
			bool hasCachedContexts;
			lock (_workerThreadLockObject)
			{
				if (generation.HasValue && generation.Value != _projectContextRefreshGeneration)
				{
					return false;
				}
				if (expectedSnapshot != null && !ReferenceEquals(_projectContextSnapshot, expectedSnapshot))
				{
					return false;
				}
				cachedSnapshot = _projectContextSnapshot;
				hasCachedContexts = cachedSnapshot.Contexts.Count > 0;
			}

			ProjectContextSnapshot appliedSnapshot = snapshot;
			if (preserveCachedProfilesOnIncomplete && !snapshot.IsComplete && hasCachedContexts)
			{
				appliedSnapshot = MergeIncompleteProjectContextSnapshot(cachedSnapshot, snapshot);
			}
			Stopwatch stopwatch = Stopwatch.StartNew();
			WorkspaceProfileSnapshotResult? profileResult = null;
			ToolboxTelemetryErrorKind errorKind = ToolboxTelemetryErrorKind.None;
			try
			{
				profileResult = CreateWorkspaceProfileSnapshot(appliedSnapshot, cancellationToken);
			}
			catch (Exception ex)
			{
				errorKind = ex is OperationCanceledException ? ToolboxTelemetryErrorKind.Cancelled : ClassifyErrorKind(ex);
				throw;
			}
			finally
			{
				try
				{
					_telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.WorkspaceProfilesGenerated, new Dictionary<string, object?>
					{
						["durationMs"] = stopwatch.ElapsedMilliseconds,
						["stage"] = operation switch { "Loaded" => "loaded", "Replayed" => "replayed", "Discovered" => "discovered", _ => "unknown" },
						["success"] = profileResult != null,
						["errorKind"] = errorKind,
						["isAuthoritative"] = appliedSnapshot.IsComplete,
						["returnedContextCount"] = appliedSnapshot.Contexts.Count,
						["returnedProfileCount"] = profileResult?.Profiles.Values.Sum(profiles => profiles.Count) ?? 0,
					}));
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Unable to record workspace profile telemetry");
				}
			}
			bool requiresAuthoritativeRefresh = RequiresAuthoritativeProjectContextRefresh(snapshot) || profileResult.RequiresAuthoritativeRefresh;
			bool notify;
			lock (_workerThreadLockObject)
			{
				if (generation.HasValue && generation.Value != _projectContextRefreshGeneration)
				{
					return false;
				}
				if (expectedSnapshot != null && !ReferenceEquals(_projectContextSnapshot, expectedSnapshot))
				{
					return false;
				}
				bool profilesChanged = !WorkspaceProfileSnapshotsEqual(_workspaceProfiles, profileResult.Profiles);
				bool hasStaleWorkspaceProfiles = exposeRefreshStatus
					&& !snapshot.IsComplete
					&& profileResult.Profiles.Values.Any(profiles => profiles.Count > 0);
				notify = !ReferenceEquals(_projectContextSnapshot, appliedSnapshot)
					|| profilesChanged
					|| _hasStaleWorkspaceProfiles != hasStaleWorkspaceProfiles;
				_projectContextSnapshot = appliedSnapshot;
				if (profilesChanged)
				{
					_workspaceProfiles = profileResult.Profiles;
				}
				_workspaceProfileIdentities = profileResult.Identities;
				_hasStaleWorkspaceProfiles = hasStaleWorkspaceProfiles;
				_projectContextSnapshotRequiresRefresh = requiresAuthoritativeRefresh;
			}
			_logger.LogInformation("{Operation} {ContextCount} project contexts", operation, appliedSnapshot.Contexts.Count);
			if (notify)
			{
				PostMainThreadUpdate();
				NotifyWorkspaceProfileLoadingChanged();
			}
			return requiresAuthoritativeRefresh;
		}

		static bool RequiresAuthoritativeProjectContextRefresh(ProjectContextSnapshot snapshot)
		{
			return !snapshot.IsComplete
				|| !snapshot.LastAuthoritativeRefreshTime.HasValue
				|| !ProjectContextCache.IsFresh(snapshot.LastAuthoritativeRefreshTime.Value);
		}

		static ProjectContextSnapshot MergeIncompleteProjectContextSnapshot(ProjectContextSnapshot cachedSnapshot, ProjectContextSnapshot refreshedSnapshot)
		{
			return ProjectContextSnapshot.MergeIncomplete(cachedSnapshot, refreshedSnapshot);
		}
	}
}
