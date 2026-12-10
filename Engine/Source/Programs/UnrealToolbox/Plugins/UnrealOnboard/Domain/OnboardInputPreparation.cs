// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Discovers defaults and validates a copied draft without presentation or deployment.</summary>
sealed class OnboardInputPreparation
{
	static readonly string[] s_valueNames = { OnboardInputNames.Port, OnboardInputNames.User, OnboardInputNames.Client,
		OnboardInputNames.Root, OnboardInputNames.ToolId, OnboardInputNames.ToolPin, OnboardInputNames.Workspace };
	readonly Func<LegRegistry> _legRegistryFactory;
	readonly IP4WorkspaceProvider _workspaceProvider;
	readonly JsonConfig<UnrealOnboardSettings> _settings;
	readonly IPerforceEnvironment _environment;
	readonly IHordeToolService _toolService;
	readonly ILogger<OnboardInputPreparation> _logger;
	readonly Func<IReadOnlyList<OnboardDrive>> _getDrives;

	public OnboardInputPreparation(Func<LegRegistry> legRegistryFactory, IP4WorkspaceProvider workspaceProvider,
		JsonConfig<UnrealOnboardSettings> settings, IPerforceEnvironment environment, IHordeToolService toolService,
		ILogger<OnboardInputPreparation> logger)
		: this(legRegistryFactory, workspaceProvider, settings, environment, toolService, logger, EnumerateDrives)
	{
	}

	internal OnboardInputPreparation(Func<LegRegistry> legRegistryFactory, IP4WorkspaceProvider workspaceProvider,
		JsonConfig<UnrealOnboardSettings> settings, IPerforceEnvironment environment, IHordeToolService toolService,
		ILogger<OnboardInputPreparation> logger, Func<IReadOnlyList<OnboardDrive>> getDrives)
	{
		_legRegistryFactory = legRegistryFactory;
		_workspaceProvider = workspaceProvider;
		_settings = settings;
		_environment = environment;
		_toolService = toolService;
		_logger = logger;
		_getDrives = getDrives;
	}

	public async Task<OnboardInputDescription> DescribeAsync(OnboardInputDraft request, CancellationToken ct)
	{
		OnboardInputDraft draft = request.Copy();
		IReadOnlyList<ResolvedLeg> legs = CopyLegs(_legRegistryFactory().Resolve(draft.Package.Legs));
		return await DescribeAsync(draft, legs, discoverWorkspaces: true, requireWorkspaceChoices: true, ct).ConfigureAwait(false);
	}

	async Task<OnboardInputDescription> DescribeAsync(OnboardInputDraft draft, IReadOnlyList<ResolvedLeg> legs, bool discoverWorkspaces, bool requireWorkspaceChoices, CancellationToken ct)
	{
		Dictionary<string, string?> values = new Dictionary<string, string?>(draft.Values, StringComparer.Ordinal);
		Dictionary<string, OnboardInputSource> sources = new Dictionary<string, OnboardInputSource>(draft.Sources, StringComparer.Ordinal);
		Dictionary<string, string?> defaults = new Dictionary<string, string?>(draft.DefaultValues, StringComparer.Ordinal);
		foreach (KeyValuePair<string, string?> value in draft.Values)
		{
			if (!draft.DefaultsResolved || !draft.ResolvedValues.TryGetValue(value.Key, out string? previous) || previous != value.Value)
			{
				sources[value.Key] = draft.IsRetry && !draft.DefaultsResolved ? OnboardInputSource.RetryHistory : OnboardInputSource.ExplicitInput;
			}
		}
		BoardingPassParameters parameters = GetParameters(draft.Package);
		Dictionary<string, BoardingPassParameterValue?> parameterValues = new Dictionary<string, BoardingPassParameterValue?>(
			parameters.CreateValues(draft.Replacements), StringComparer.Ordinal);
		foreach (string name in parameterValues.Keys.Where(name => !draft.Parameters.ContainsKey(name)))
		{
			sources[name] = OnboardInputSource.Package;
		}
		foreach (KeyValuePair<string, BoardingPassParameterValue?> value in draft.Parameters)
		{
			parameterValues[value.Key] = value.Value;
			if (!draft.DefaultsResolved || !draft.ResolvedParameters.TryGetValue(value.Key, out BoardingPassParameterValue? previous) || previous != value.Value)
			{
				sources[value.Key] = draft.IsRetry && !draft.DefaultsResolved ? OnboardInputSource.RetryHistory : OnboardInputSource.ExplicitInput;
			}
		}
		List<OnboardRequirement> requirements = new List<OnboardRequirement>();
		P4Workspace[] workspaces = Array.Empty<P4Workspace>();
		StringComparison workspaceNameComparison = draft.WorkspaceReview?.Check.StreamComparison ?? draft.WorkspaceNameComparison;
		P4Workspace? selected = draft.SelectedWorkspace;
		OnboardWorkspaceReview? workspaceReview = draft.WorkspaceReview;
		if (legs.Any(leg => leg.Instance is DeployLeg))
		{
			if (!draft.DefaultsResolved)
			{
				SetDefault(OnboardInputNames.Port, _environment.GetValue("P4PORT"), OnboardInputSource.Environment);
				SetDefault(OnboardInputNames.User, new PerforceSettings(_environment).UserName, OnboardInputSource.Environment);
				SetDefault(OnboardInputNames.Client, _environment.GetValue("P4CLIENT"), OnboardInputSource.Environment);
				SetDefault(OnboardInputNames.ToolId, _settings.Current.DeployToolId, OnboardInputSource.Settings);
				SetDefault(OnboardInputNames.ToolPin, _settings.Current.DeployToolPinnedDeploymentId, OnboardInputSource.Settings);
			}
			bool workspaceNameSupplied = values.TryGetValue(OnboardInputNames.Workspace, out string? workspaceName);
			string? port = values.GetValueOrDefault(OnboardInputNames.Port);
			string? user = values.GetValueOrDefault(OnboardInputNames.User);
			bool workspaceDiscoveryAttempted = false;
			bool workspaceDiscoveryFailed = false;
			try
			{
				if (discoverWorkspaces && !string.IsNullOrWhiteSpace(port))
				{
					workspaceDiscoveryAttempted = true;
					P4WorkspaceList result = await _workspaceProvider.GetWorkspacesAsync(port, user, ct).ConfigureAwait(false);
					workspaces = result.Workspaces.ToArray();
					workspaceNameComparison = result.NameComparison;
				}
			}
			catch (OperationCanceledException) when (ct.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				workspaceDiscoveryFailed = true;
				_logger.LogInformation(ex, "Unable to discover Onboard workspace choices.");
				if (requireWorkspaceChoices)
				{
					requirements.Add(new OnboardRequirement(OnboardRequirementKind.Prerequisite,
						"Could not list workspace choices. Check the Perforce connection and prepare again.", new[] { OnboardInputNames.Workspace }, "Perforce"));
				}
			}
			if (selected != null && workspaceNameSupplied && !string.Equals(workspaceName, selected.Name, workspaceNameComparison))
			{
				selected = null;
				workspaceReview = null;
				if (workspaceName == null)
				{
					foreach (string name in new[] { OnboardInputNames.Client, OnboardInputNames.Root })
					{
						if (sources.GetValueOrDefault(name) == OnboardInputSource.WorkspaceSelection)
						{
							values[name] = null;
							sources.Remove(name);
						}
					}
				}
			}
			if (selected == null && workspaceNameSupplied && workspaceName != null && workspaceDiscoveryAttempted && !workspaceDiscoveryFailed)
			{
				selected = workspaces.FirstOrDefault(workspace => string.Equals(workspace.Name, workspaceName, workspaceNameComparison));
				if (selected == null)
				{
					requirements.Add(new OnboardRequirement(OnboardRequirementKind.Input, "Choose an available workspace.", new[] { OnboardInputNames.Workspace }));
				}
			}
			if (draft.DefaultsResolved && draft.ResolvedValues.TryGetValue(OnboardInputNames.Workspace, out string? previousWorkspace)
				&& previousWorkspace != selected?.Name)
			{
				workspaceReview = null;
			}
			if (selected != null)
			{
				SetWorkspaceValue(OnboardInputNames.Port, selected.Port);
				SetWorkspaceValue(OnboardInputNames.User, selected.User);
				SetWorkspaceValue(OnboardInputNames.Client, selected.Name);
				SetWorkspaceValue(OnboardInputNames.Root, selected.Root);
				values[OnboardInputNames.Workspace] = selected.Name;
				sources[OnboardInputNames.Workspace] = OnboardInputSource.WorkspaceSelection;
			}
			if (!draft.DefaultsResolved && !draft.IsRetry && selected == null)
			{
				string stream = OnboardWorkspaceSuggestion.NamePart(string.IsNullOrWhiteSpace((draft.Package as BoardingPass)?.Stream)
					? draft.Package.Identifier : ((BoardingPass)draft.Package).Stream);
				string suffix = Guid.NewGuid().ToString("N")[..8];
				if (!draft.Values.ContainsKey(OnboardInputNames.Client))
				{
					defaults[OnboardInputNames.Client] = values[OnboardInputNames.Client] = OnboardWorkspaceSuggestion.ClientName(values.GetValueOrDefault(OnboardInputNames.User) ?? Environment.UserName,
						Environment.MachineName, stream, suffix);
					sources[OnboardInputNames.Client] = OnboardInputSource.WorkspaceSuggestion;
				}
				if (!draft.Values.ContainsKey(OnboardInputNames.Root))
				{
					OnboardDrive? drive = OnboardWorkspaceSuggestion.SelectDrive(_getDrives(), workspaces, Path.GetPathRoot(Environment.SystemDirectory));
					if (drive != null)
					{
						defaults[OnboardInputNames.Root] = values[OnboardInputNames.Root] = Path.Combine(drive.Root, "Workspaces", $"{stream}_{suffix}");
						sources[OnboardInputNames.Root] = OnboardInputSource.WorkspaceSuggestion;
					}
				}
			}
			ResolvedLeg deploy = legs.Single(leg => leg.Instance is DeployLeg);
			string fallbackTool = values.GetValueOrDefault(OnboardInputNames.ToolId) ?? "";
			string? fallbackPin = values.GetValueOrDefault(OnboardInputNames.ToolPin);
			(string toolId, string? pin) = DeployLeg.ResolveToolIdentity(deploy.Declaration.Config, fallbackTool, fallbackPin, _logger, out bool toolDeclared, out bool pinDeclared);
			if (toolDeclared)
			{
				sources[OnboardInputNames.ToolId] = OnboardInputSource.Package;
				defaults[OnboardInputNames.ToolId] = toolId;
			}
			if (pinDeclared)
			{
				sources[OnboardInputNames.ToolPin] = OnboardInputSource.Package;
				defaults[OnboardInputNames.ToolPin] = pin;
			}
			values[OnboardInputNames.ToolId] = toolId;
			values[OnboardInputNames.ToolPin] = pin;
		}
		ct.ThrowIfCancellationRequested();
		draft = draft with
		{
			Values = new ReadOnlyDictionary<string, string?>(values),
			Parameters = new ReadOnlyDictionary<string, BoardingPassParameterValue?>(parameterValues),
			Sources = new ReadOnlyDictionary<string, OnboardInputSource>(sources),
			SelectedWorkspace = selected,
			WorkspaceReview = workspaceReview,
			DefaultsResolved = true,
			WorkspaceNameComparison = workspaceNameComparison,
			DefaultValues = new ReadOnlyDictionary<string, string?>(defaults),
			ResolvedValues = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>(values, StringComparer.Ordinal)),
			ResolvedParameters = new ReadOnlyDictionary<string, BoardingPassParameterValue?>(new Dictionary<string, BoardingPassParameterValue?>(parameterValues, StringComparer.Ordinal)),
		};
		IReadOnlyList<OnboardInputField> fields = DescribeFields(draft, workspaces, legs.Any(leg => leg.Instance is DeployLeg));
		return new OnboardInputDescription(draft, fields, Array.AsReadOnly(workspaces), requirements.AsReadOnly());

		void SetDefault(string name, string? value, OnboardInputSource source)
		{
			defaults[name] = value;
			if (!values.ContainsKey(name))
			{
				values[name] = value;
				sources[name] = source;
			}
			else if (!sources.ContainsKey(name))
			{
				sources[name] = draft.IsRetry ? OnboardInputSource.RetryHistory : OnboardInputSource.ExplicitInput;
			}
		}

		void SetWorkspaceValue(string name, string? value)
		{
			if (!sources.TryGetValue(name, out OnboardInputSource source) || source is not (OnboardInputSource.ExplicitInput or OnboardInputSource.RetryHistory))
			{
				values[name] = value ?? values.GetValueOrDefault(name);
				sources[name] = OnboardInputSource.WorkspaceSelection;
			}
		}
	}

	public async Task<OnboardPreparationResult> PrepareAsync(object owner, OnboardInputDraft request, CancellationToken ct)
	{
		OnboardInputDraft frozen = request.Copy();
		IReadOnlyList<ResolvedLeg> legs;
		try
		{
			legs = CopyLegs(_legRegistryFactory().Resolve(frozen.Package.Legs));
			JourneyExecution.DependencyOrder(legs);
		}
		catch (Exception ex) when (ex is LegTypeNotRegisteredException or DuplicateDeclaredLegException or LegDependencyException)
		{
			OnboardRequirement requirement = new OnboardRequirement(OnboardRequirementKind.Prerequisite, ex.Message, Array.Empty<string>());
			OnboardInputDescription unavailable = new OnboardInputDescription(frozen, Array.Empty<OnboardInputField>(), Array.Empty<P4Workspace>(), new[] { requirement });
			return new OnboardPreparationResult(OnboardPreparationStatus.ValidationFailed, unavailable, new[] { requirement });
		}
		bool discoverWorkspaces = frozen.Values.GetValueOrDefault(OnboardInputNames.Workspace) != null
			|| (!frozen.DefaultsResolved && !frozen.IsRetry && !frozen.Values.ContainsKey(OnboardInputNames.Root));
		OnboardInputDescription description = await DescribeAsync(frozen, legs, discoverWorkspaces,
			requireWorkspaceChoices: frozen.Values.GetValueOrDefault(OnboardInputNames.Workspace) != null, ct).ConfigureAwait(false);
		OnboardInputDraft draft = description.Draft;
		List<OnboardRequirement> errors = new List<OnboardRequirement>();
		bool onlyMissingInputs = description.Requirements.Count == 0;
		foreach (string name in draft.Values.Keys.Where(name => !s_valueNames.Contains(name, StringComparer.Ordinal)))
		{
			errors.Add(new OnboardRequirement(OnboardRequirementKind.Input, $"Unknown Onboard input '{name}'.", new[] { name }));
			onlyMissingInputs = false;
		}
		BoardingPassParameters parameters = GetParameters(draft.Package);
		foreach (string name in draft.Parameters.Keys.Where(name => !parameters.Definitions.Any(definition => definition.Argument == name)))
		{
			errors.Add(new OnboardRequirement(OnboardRequirementKind.Input, $"The boarding pass does not declare '{name}'.", new[] { name }));
			onlyMissingInputs = false;
		}
		foreach (OnboardInputField field in description.Fields.Where(field => field.Error != null))
		{
			errors.Add(new OnboardRequirement(OnboardRequirementKind.Input, field.Error!, new[] { field.Name }));
			onlyMissingInputs &= field.Required && IsMissingRequiredValue(field, draft);
		}
		List<OnboardRequirement> requirements = new List<OnboardRequirement>(description.Requirements);
		requirements.AddRange(errors);
		if (requirements.Count > 0)
		{
			return new OnboardPreparationResult(onlyMissingInputs ? OnboardPreparationStatus.InputRequired : OnboardPreparationStatus.ValidationFailed,
				description, requirements.AsReadOnly());
		}
		if (legs.Count == 0)
		{
			return Failure("The package declares no executable legs.");
		}
		FlightPlanContext context = draft.LegInputs.Copy();
		OnboardWorkspaceReview? review = null;
		if (legs.Any(leg => leg.Instance is DeployLeg))
		{
			string? port = draft.Values.GetValueOrDefault(OnboardInputNames.Port);
			string? user = draft.Values.GetValueOrDefault(OnboardInputNames.User);
			string client = draft.Values[OnboardInputNames.Client]!;
			string root = draft.Values[OnboardInputNames.Root]!;
			string? stream = (draft.Package as BoardingPass)?.Stream;
			P4WorkspaceValidation check;
			try
			{
				check = File.Exists(Path.TrimEndingDirectorySeparator(Path.GetFullPath(root)))
					? new P4WorkspaceValidation("Choose a folder, not an existing file.")
					: await _workspaceProvider.ValidateWorkspaceAsync(port, user, client, root, stream, ct).ConfigureAwait(false);
			}
			catch (OperationCanceledException) when (ct.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogInformation(ex, "Unable to validate the Onboard workspace.");
				return Failure("Could not verify the workspace. Check the Perforce connection and prepare again.", "Perforce");
			}
			review = new OnboardWorkspaceReview(port, user, client, root, stream, check);
			if (!check.IsValid)
			{
				return Failure(check.Message ?? "Resolve opened files before changing the workspace stream.", "Perforce", review);
			}
			if ((draft.WorkspaceReview == null && check.Workspace != null) || (draft.WorkspaceReview != null && draft.WorkspaceReview != review))
			{
				OnboardRequirement requirement = new OnboardRequirement(OnboardRequirementKind.Review,
					"Workspace details changed. Review the current workspace and prepare again.", new[] { OnboardInputNames.Workspace }, "Perforce", "Review workspace");
				return new OnboardPreparationResult(OnboardPreparationStatus.ReviewRequired, description, new[] { requirement }, WorkspaceReview: review);
			}
			try
			{
				await _toolService.CheckAvailabilityAsync(draft.Values[OnboardInputNames.ToolId]!, draft.Values.GetValueOrDefault(OnboardInputNames.ToolPin), ct).ConfigureAwait(false);
			}
			catch (HordeToolException ex)
			{
				OnboardRequirement requirement = FromHordeFailure(ex);
				return new OnboardPreparationResult(ex.Kind == HordeToolFailureKind.AuthenticationRequired ? OnboardPreparationStatus.AuthenticationRequired
					: OnboardPreparationStatus.ValidationFailed, description, new[] { requirement }, WorkspaceReview: review);
			}
			catch (OperationCanceledException) when (ct.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogInformation(ex, "Unable to check the Onboard deployment tool.");
				return Failure("Could not verify the deployment tool. Check the Horde connection and prepare again.", "Horde", review);
			}
			context.Set(DeployLeg.PortKey, port);
			context.Set(DeployLeg.UserKey, user);
			context.Set(DeployLeg.ClientKey, client);
			context.Set(DeployLeg.RootKey, root);
			context.Set(DeployLeg.ToolIdKey, draft.Values[OnboardInputNames.ToolId]);
			context.Set(DeployLeg.ToolPinKey, draft.Values.GetValueOrDefault(OnboardInputNames.ToolPin));
			context.Set(DeployLeg.WorkspaceReviewKey, review);
			context.Set(DeployLeg.UnattendedKey, draft.Unattended);
		}
		parameters.Confirm(context, draft.Parameters);
		ct.ThrowIfCancellationRequested();
		draft = draft with { WorkspaceReview = review };
		return new OnboardPreparationResult(OnboardPreparationStatus.Ready, description, Array.Empty<OnboardRequirement>(),
			new PreparedOnboardOperation(owner, draft, context, legs), review);

		OnboardPreparationResult Failure(string message, string? service = null, OnboardWorkspaceReview? checkedReview = null)
		{
			OnboardRequirement requirement = new OnboardRequirement(OnboardRequirementKind.Prerequisite, message,
				service == "Perforce" ? new[] { OnboardInputNames.Workspace } : Array.Empty<string>(), service);
			return new OnboardPreparationResult(OnboardPreparationStatus.ValidationFailed, description, new[] { requirement }, WorkspaceReview: checkedReview);
		}
	}

	public static OnboardInputDraft CreateRetryDraft(Journey journey)
	{
		if (journey.State is not (JourneyState.Failed or JourneyState.Cancelled))
		{
			throw new InvalidOperationException("Only failed or cancelled journeys can be retried.");
		}
		DeclaredLeg? unsupported = journey.Pass.Legs.FirstOrDefault(leg => leg.Type != "deploy");
		if (unsupported != null)
		{
			throw new LegRetryNotSupportedException(unsupported.Type);
		}
		Dictionary<string, string?> values = new Dictionary<string, string?>(StringComparer.Ordinal);
		string[] names = { OnboardInputNames.Port, OnboardInputNames.User, OnboardInputNames.Client, OnboardInputNames.Root };
		string[] keys = { DeployLeg.PortKey, DeployLeg.UserKey, DeployLeg.ClientKey, DeployLeg.RootKey };
		IReadOnlyDictionary<string, System.Text.Json.Nodes.JsonNode> snapshot = journey.Context.Snapshot();
		for (int index = 0; index < names.Length; index++)
		{
			if (snapshot.ContainsKey(keys[index]))
			{
				values[names[index]] = journey.Context.Get<string>(keys[index]);
			}
		}
		if (journey.Context.Get<string>(DeployLeg.ToolIdKey) is string toolId)
		{
			values[OnboardInputNames.ToolId] = toolId;
			values[OnboardInputNames.ToolPin] = journey.Context.Get<string>(DeployLeg.ToolPinKey);
		}
		return new OnboardInputDraft(journey.Pass)
		{
			Values = new ReadOnlyDictionary<string, string?>(values),
			Parameters = GetParameters(journey.Pass).ReadConfirmedValues(journey.Context),
			IsRetry = true,
			Unattended = journey.Context.Get<bool>(DeployLeg.UnattendedKey),
		};
	}

	internal static string? ValidateDeployFields(string? port, string? user, string? client, string? root)
		=> WorkspaceValidation.Validate(client, root) ?? (string.IsNullOrWhiteSpace(port) ? "Enter a Perforce server or select a workspace."
			: string.IsNullOrWhiteSpace(user) ? "Enter the Perforce user." : null);

	static bool IsMissingRequiredValue(OnboardInputField field, OnboardInputDraft draft)
	{
		BoardingPassParameterValue? value = field.Parameter == null ? field.EffectiveValue : draft.Parameters.GetValueOrDefault(field.Name);
		if (field.Parameter != null)
		{
			return (value == null || value is ParameterText { Value.Length: 0 })
				&& (field.Parameter with { Required = false }).Validate(value) == null;
		}
		return value == null || value is ParameterText text && string.IsNullOrWhiteSpace(text.Value);
	}

	static IReadOnlyList<ResolvedLeg> CopyLegs(IReadOnlyList<ResolvedLeg> legs) => Array.AsReadOnly(legs.Select(leg => leg.Copy()).ToArray());

	static BoardingPassParameters GetParameters(TravelPackage package) => package is BoardingPass pass ? pass.Parameters : BoardingPassParameters.Empty;

	internal static OnboardRequirement FromHordeFailure(HordeToolException exception) => new OnboardRequirement(exception.Kind switch
	{
		HordeToolFailureKind.AuthenticationRequired => OnboardRequirementKind.Authentication,
		HordeToolFailureKind.AuthorizationDenied => OnboardRequirementKind.Authorization,
		_ => OnboardRequirementKind.Prerequisite,
	}, exception.Message, new[] { OnboardInputNames.ToolId }, "Horde", exception.Kind == HordeToolFailureKind.AuthenticationRequired ? "Sign in to Horde and prepare again" : null);

	static IReadOnlyList<OnboardInputField> DescribeFields(OnboardInputDraft draft, IReadOnlyList<P4Workspace> workspaces, bool deploy)
	{
		List<OnboardInputField> fields = new List<OnboardInputField>();
		if (deploy)
		{
			AddText(OnboardInputNames.Port, "Perforce server", "The server that owns the workspace.", true,
				string.IsNullOrWhiteSpace(draft.Values.GetValueOrDefault(OnboardInputNames.Port)) ? "Enter a Perforce server or select a workspace." : null);
			AddText(OnboardInputNames.User, "Perforce user", "The account used for workspace checks and deployment.", true,
				string.IsNullOrWhiteSpace(draft.Values.GetValueOrDefault(OnboardInputNames.User)) ? "Enter the Perforce user." : null);
			string? client = draft.Values.GetValueOrDefault(OnboardInputNames.Client);
			string? root = draft.Values.GetValueOrDefault(OnboardInputNames.Root);
			string? clientError = WorkspaceValidation.Validate(client, Path.Combine(Path.GetTempPath(), "onboard-validation"));
			AddText(OnboardInputNames.Client, "Workspace name", "The Perforce client workspace name.", true, clientError);
			AddText(OnboardInputNames.Root, "Workspace root", "A full folder path outside other workspaces.", true,
				WorkspaceValidation.Validate("onboard-validation", root));
			AddText(OnboardInputNames.ToolId, "Deploy tool", "Package configuration independently overrides the configured tool identity.", true,
				string.IsNullOrWhiteSpace(draft.Values.GetValueOrDefault(OnboardInputNames.ToolId)) ? "Choose a deploy tool identity." : null);
			AddText(OnboardInputNames.ToolPin, "Deployment pin", "Null selects the latest deployment.", false, null);
			fields.Add(new OnboardInputField(OnboardInputNames.Stream, BoardingPassParameterType.String, "Package stream", "The target stream comes from the package.", false,
				true, false, Array.Empty<BoardingPassParameterOption>(), Text((draft.Package as BoardingPass)?.Stream), Text((draft.Package as BoardingPass)?.Stream), OnboardInputSource.Package, null));
			string? selectedError = draft.SelectedWorkspace is P4Workspace selected && (!string.Equals(selected.Name, client, draft.WorkspaceNameComparison)
				|| !WorkspaceValidation.SamePath(selected.Root, draft.Values.GetValueOrDefault(OnboardInputNames.Root))
				|| (selected.Port != null && selected.Port != draft.Values.GetValueOrDefault(OnboardInputNames.Port))
				|| (selected.User != null && selected.User != draft.Values.GetValueOrDefault(OnboardInputNames.User)))
				? "The selected workspace must keep its existing name and root and use its server and user." : null;
			fields.Add(new OnboardInputField(OnboardInputNames.Workspace, BoardingPassParameterType.ComboBox, "Existing workspace", "Select a workspace or supply a new name and root.",
				false, false, false, Array.AsReadOnly(workspaces.Select(workspace => new BoardingPassParameterOption(new ParameterText(workspace.Name), workspace.Name)).ToArray()),
				null, Text(draft.SelectedWorkspace?.Name), draft.SelectedWorkspace == null ? null : OnboardInputSource.WorkspaceSelection, selectedError));
		}
		foreach (BoardingPassParameter parameter in GetParameters(draft.Package).Definitions)
		{
			BoardingPassParameterValue? value = draft.Parameters.GetValueOrDefault(parameter.Argument);
			fields.Add(new OnboardInputField(parameter.Argument, parameter.Type, parameter.Label, parameter.Description, parameter.Required, false, parameter.FreeInput,
				Array.AsReadOnly(parameter.Options.ToArray()), parameter.Default, parameter.IsSecret ? null : value,
				draft.Sources.GetValueOrDefault(parameter.Argument, OnboardInputSource.Package), parameter.Validate(value), parameter));
		}
		return fields.AsReadOnly();

		void AddText(string name, string label, string description, bool required, string? error)
		{
			BoardingPassParameterValue? value = Text(draft.Values.GetValueOrDefault(name));
			OnboardInputSource? source = draft.Sources.TryGetValue(name, out OnboardInputSource selectedSource) ? selectedSource : null;
			fields.Add(new OnboardInputField(name, BoardingPassParameterType.String, label, description, required,
				source == OnboardInputSource.Package, true, Array.Empty<BoardingPassParameterOption>(), Text(draft.DefaultValues.GetValueOrDefault(name)), value, source, error));
		}
	}

	static ParameterText? Text(string? value) => value == null ? null : new ParameterText(value);

	static IReadOnlyList<OnboardDrive> EnumerateDrives() => EnumerateDrives(DriveInfo.GetDrives);

	internal static IReadOnlyList<OnboardDrive> EnumerateDrives(Func<DriveInfo[]> getDrives)
	{
		List<OnboardDrive> drives = new List<OnboardDrive>();
		DriveInfo[] available;
		try
		{
			available = getDrives();
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			return Array.Empty<OnboardDrive>();
		}
		foreach (DriveInfo drive in available)
		{
			try
			{
				if (drive.DriveType == DriveType.Fixed && drive.IsReady)
				{
					drives.Add(new OnboardDrive(drive.RootDirectory.FullName, drive.AvailableFreeSpace));
				}
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
			}
		}
		return drives.AsReadOnly();
	}
}
