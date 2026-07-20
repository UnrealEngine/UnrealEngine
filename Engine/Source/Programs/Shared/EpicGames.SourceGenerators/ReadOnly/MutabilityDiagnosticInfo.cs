// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.SourceGenerators.Diagnostics;
using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// EPICROW001: a wrapped property exposes a type (<paramref name="ExposedTypeName"/>) that is not
/// provably read-only, so the generated wrapper does not actually prevent callers from mutating it.
/// </summary>
internal sealed record MutabilityDiagnosticInfo(LocationInfo? Location, string ExposedTypeName, string PropertyName)
	: DiagnosticInfo(MutabilityAnalyzer.InteriorMutability.Id, Location)
{
	public override Diagnostic ToDiagnostic() =>
		Diagnostic.Create(MutabilityAnalyzer.InteriorMutability, ReportLocation, ExposedTypeName, PropertyName);
}
