// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.Diagnostics;

/// <summary>
/// An equatable description of a diagnostic, carried out of the transform and reported during source
/// output. Value-equatable (so the incremental pipeline still caches it) due to record semantics.
/// </summary>
internal abstract record DiagnosticInfo(string Id, LocationInfo? Location)
{
	/// <summary>
	/// Builds the Roslyn diagnostic to report.
	/// </summary>
	public abstract Diagnostic ToDiagnostic();

	/// <summary>
	/// The resolved report location, or <see cref="Microsoft.CodeAnalysis.Location.None"/>.
	/// </summary>
	protected Location ReportLocation => Location?.ToLocation() ?? Microsoft.CodeAnalysis.Location.None;
}
