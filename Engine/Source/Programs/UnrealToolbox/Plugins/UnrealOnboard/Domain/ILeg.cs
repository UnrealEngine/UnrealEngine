// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using System.Text.Json.Nodes;
using EpicGames.Core;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// One leg type — a compiled, DI-composed class carrying the whole of that leg, both halves (D-LC-9): the flight-plan
/// form section the user edits (an observable the section's own view binds to, gating Confirm through
/// <see cref="IsValid"/> and freezing its input through <see cref="SeedContext"/>) and the <see cref="ExecuteAsync"/>
/// executor, calling the services its own constructor takes rather than declaring requirements for a generic layer to
/// resolve. A package's <see cref="DeclaredLeg.Type"/> selects one registered implementation by exact key, which the
/// implementation declares once through <see cref="LegTypeAttribute"/>.
/// <para>
/// An implementation holds no resource needing disposal: instances are transient and <see cref="LegRegistry"/> resolves
/// them from the root container, which disposes tracked transients only when the app itself shuts down — so an
/// <see cref="IDisposable"/> leg type would accumulate one undisposed instance per flight-plan launch. A leg type that
/// needs one requires a per-launch DI scope tied to the flight plan's lifetime, which does not exist.
/// </para>
/// </summary>
interface ILeg : INotifyPropertyChanged
{
	/// <summary>
	/// Whether this leg's form section holds enough for the journey to run — the flight plan gates Confirm on every
	/// section being valid. A leg type that requires nothing of the user is always valid.
	/// <para>
	/// The flight plan re-reads this whenever a section raises <see cref="INotifyPropertyChanged.PropertyChanged"/> for
	/// any property, so an implementation whose validity moves with its own observable fields needs nothing further of
	/// it — validity that moves with something unobserved never reaches the gating.
	/// </para>
	/// </summary>
	bool IsValid { get; }

	/// <summary>Whether a property notification invalidates an in-progress confirmation.</summary>
	bool IsInputProperty(string? propertyName) => true;

	/// <summary>Checks external prerequisites before a journey is created.</summary>
	Task<bool> ValidateAsync(CancellationToken ct) => Task.FromResult(IsValid);

	/// <summary>
	/// Writes this leg's confirmed form input into the journey's shared <paramref name="context"/> under this leg
	/// type's own keys. Called once, at flight-plan confirm, so a run uses what the user confirmed rather than whatever
	/// the still-editable form holds when the journey reaches this leg; <see cref="ExecuteAsync"/> reads it back from
	/// the same store. A leg type with no form input writes nothing.
	/// </summary>
	void SeedContext(IFlightPlanContext context);

	/// <summary>Restores saved form input for review. Unsupported leg types must not silently use defaults.</summary>
	bool TryRestoreInputs(IFlightPlanContext context) => false;

	/// <summary>
	/// Runs the leg. <paramref name="config"/> is the declaring entry's own payload, whose shape only this leg type
	/// reads; <paramref name="journeyDir"/> is the journey's on-disk data folder (D-A-17) and
	/// <paramref name="package"/> the package being deployed, both passed straight through from the runner, which
	/// already holds them; <paramref name="context"/> carries the flight plan's user input and the keys earlier legs
	/// wrote, and is where this leg writes anything a later, dependent leg reads.
	/// </summary>
	Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct);
}

/// <summary>
/// Declares a leg type's key, read off an already-registered <see cref="ILeg"/> instance's type — the key, not the CLR
/// type name, matches a package's <see cref="DeclaredLeg.Type"/>, so renaming the class does not change what a package
/// declares. Declared once on the type, the same way <see cref="AppStorageIdAttribute"/> declares a storage id.
/// </summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = false)]
sealed class LegTypeAttribute : Attribute
{
	/// <summary>The leg type's key. Unique across registered leg types — a duplicate is a registration bug.</summary>
	public string Type { get; }

	public LegTypeAttribute(string type) => Type = type;
}

/// <summary>
/// Receives output lines pushed by a leg executor — the host <see cref="OutputLine"/>, each tagged with its
/// source stream (stdout/stderr). Higher-level severity, if any, is derived from the line downstream (OQ-5).
/// </summary>
interface IOutputWriter
{
	void Write(OutputLine line);
}

enum LegResult { Completed, Failed, Cancelled }
