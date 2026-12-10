// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;

namespace UnrealToolbox.Plugins.UnrealOnboard;

static class OnboardInputNames
{
	public const string Port = "port";
	public const string User = "user";
	public const string Client = "client";
	public const string Root = "root";
	public const string ToolId = "toolId";
	public const string ToolPin = "pinnedDeploymentId";
	public const string Workspace = "workspace";
	public const string Stream = "stream";
}

enum OnboardInputSource { ExplicitInput, RetryHistory, Settings, Environment, WorkspaceSelection, WorkspaceSuggestion, Package }
enum OnboardPreparationStatus { Ready, InputRequired, ReviewRequired, AuthenticationRequired, ValidationFailed }
enum OnboardRequirementKind { Input, Review, Authentication, Authorization, Prerequisite, Resource }

/// <summary>A local request. Dictionary membership distinguishes omission from an explicit null value.</summary>
sealed record OnboardInputDraft(TravelPackage Package)
{
	public IReadOnlyDictionary<string, string?> Values { get; init; } = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>());
	public IReadOnlyDictionary<string, BoardingPassParameterValue?> Parameters { get; init; } = new ReadOnlyDictionary<string, BoardingPassParameterValue?>(new Dictionary<string, BoardingPassParameterValue?>());
	public IReadOnlyDictionary<string, string?> Replacements { get; init; } = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>());
	public P4Workspace? SelectedWorkspace { get; init; }
	public OnboardWorkspaceReview? WorkspaceReview { get; init; }
	public bool Unattended { get; init; }
	public bool IsRetry { get; init; }
	internal FlightPlanContext LegInputs { get; init; } = new FlightPlanContext();
	internal bool DefaultsResolved { get; init; }
	internal StringComparison WorkspaceNameComparison { get; init; } = StringComparison.Ordinal;
	internal IReadOnlyDictionary<string, string?> DefaultValues { get; init; } = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>());
	internal IReadOnlyDictionary<string, string?> ResolvedValues { get; init; } = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>());
	internal IReadOnlyDictionary<string, BoardingPassParameterValue?> ResolvedParameters { get; init; } = new ReadOnlyDictionary<string, BoardingPassParameterValue?>(new Dictionary<string, BoardingPassParameterValue?>());
	internal IReadOnlyDictionary<string, OnboardInputSource> Sources { get; init; } = new ReadOnlyDictionary<string, OnboardInputSource>(new Dictionary<string, OnboardInputSource>());

	internal OnboardInputDraft Copy() => this with
	{
		Values = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>(Values, StringComparer.Ordinal)),
		Parameters = new ReadOnlyDictionary<string, BoardingPassParameterValue?>(new Dictionary<string, BoardingPassParameterValue?>(Parameters, StringComparer.Ordinal)),
		Replacements = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>(Replacements, StringComparer.Ordinal)),
		DefaultValues = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>(DefaultValues, StringComparer.Ordinal)),
		ResolvedValues = new ReadOnlyDictionary<string, string?>(new Dictionary<string, string?>(ResolvedValues, StringComparer.Ordinal)),
		ResolvedParameters = new ReadOnlyDictionary<string, BoardingPassParameterValue?>(new Dictionary<string, BoardingPassParameterValue?>(ResolvedParameters, StringComparer.Ordinal)),
		Sources = new ReadOnlyDictionary<string, OnboardInputSource>(new Dictionary<string, OnboardInputSource>(Sources, StringComparer.Ordinal)),
		LegInputs = LegInputs.Copy(),
	};
}

/// <summary>The exact workspace details and intended change that the caller reviewed.</summary>
sealed record OnboardWorkspaceReview(string? Port, string? User, string Client, string Root, string? TargetStream, P4WorkspaceValidation Check);

/// <summary>Input metadata that uses the boarding-pass parameter type and validation contract.</summary>
sealed record OnboardInputField(string Name, BoardingPassParameterType Type, string Label, string? Description, bool Required,
	bool Derived, bool FreeInput, IReadOnlyList<BoardingPassParameterOption> Options, BoardingPassParameterValue? Default,
	BoardingPassParameterValue? EffectiveValue, OnboardInputSource? Source, string? Error, BoardingPassParameter? Parameter = null);

sealed record OnboardRequirement(OnboardRequirementKind Kind, string Message, IReadOnlyList<string> Fields, string? Service = null, string? RecoveryAction = null);

sealed class OnboardRequirementException : Exception
{
	public OnboardRequirement Requirement { get; }
	public OnboardRequirementException(OnboardRequirement requirement) : base(requirement.Message) => Requirement = requirement;
}

sealed record OnboardInputDescription(OnboardInputDraft Draft, IReadOnlyList<OnboardInputField> Fields,
	IReadOnlyList<P4Workspace> Workspaces, IReadOnlyList<OnboardRequirement> Requirements);

sealed record OnboardPreparationResult(OnboardPreparationStatus Status, OnboardInputDescription Description,
	IReadOnlyList<OnboardRequirement> Requirements, PreparedOnboardOperation? Prepared = null, OnboardWorkspaceReview? WorkspaceReview = null);

/// <summary>Runtime-owned accepted data. The coordinator consumes this value once under its queue gate.</summary>
sealed class PreparedOnboardOperation
{
	internal object Owner { get; }
	internal FlightPlanContext Context { get; }
	internal IReadOnlyList<ResolvedLeg> Legs { get; }
	internal bool Consumed { get; set; }
	public OnboardInputDraft Draft { get; }
	public IReadOnlyFlightPlanContext Inputs => Context.AsReadOnly();

	internal PreparedOnboardOperation(object owner, OnboardInputDraft draft, FlightPlanContext context, IReadOnlyList<ResolvedLeg> legs)
	{
		Owner = owner;
		Draft = draft.Copy();
		Context = context.Copy();
		Legs = Array.AsReadOnly(legs.Select(leg => leg.Copy()).ToArray());
	}
}

sealed record OnboardFormResult(OnboardInputDraft Draft, string? JourneyId);

sealed class LegRetryNotSupportedException : Exception
{
	public string Type { get; }

	public LegRetryNotSupportedException(string type)
		: base($"The '{type}' step does not support restoring saved inputs. Start a new journey from the catalog.") => Type = type;
}
