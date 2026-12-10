// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.SourceGenerators.Diagnostics;
using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.Uht;

/// <summary>
/// Diagnostics reported by <see cref="UhtSourceGenerator"/>.
/// </summary>
internal static class UhtSourceGeneratorDiagnostics
{
#pragma warning disable RS2008 // Enable analyzer release tracking
	/// <summary>
	/// UHTC001: the generator has no serialization for a member's type, so it cannot include it.
	/// </summary>
	public static readonly DiagnosticDescriptor UnsupportedMemberType = new(
		id: "UHTC001",
		title: "Unsupported input cache member type",
		messageFormat: "Member '{0}' has type '{1}', which the UHT input cache generator cannot serialize",
		category: "Usage",
		defaultSeverity: DiagnosticSeverity.Error,
		isEnabledByDefault: true,
		description: "Supported types are the integral primitives, bool, string, enums, UhtType derived references, [UhtEngineType] types, and lists or arrays of those. Serialize anything else by hand from an OnCacheReadEnd/OnCacheWriteEnd hook instead of marking it [UhtElement].");

	/// <summary>
	/// UHTC002: a marked member cannot be assigned, so the generated constructor could not read it.
	/// </summary>
	public static readonly DiagnosticDescriptor MemberNotAssignable = new(
		id: "UHTC002",
		title: "Input cache member is not assignable",
		messageFormat: "Member '{0}' cannot be assigned from a constructor, so the UHT input cache generator cannot read it",
		category: "Usage",
		defaultSeverity: DiagnosticSeverity.Error,
		isEnabledByDefault: true,
		description: "A [UhtElement] property must be an auto-property or have a setter, and a [UhtElement] field must not be const or static. Computed properties should be recomputed in an OnCacheReadEnd hook rather than cached.");

	/// <summary>
	/// UHTC003: a member is marked [UhtElement] on a type that never opted in, so it is ignored.
	/// </summary>
	public static readonly DiagnosticDescriptor MemberOnUnmarkedType = new(
		id: "UHTC003",
		title: "Input cache member on an unmarked type",
		messageFormat: "Member '{0}' is marked [UhtElement] but its containing type is not marked [UhtEngineClass] or [UhtNonEngineType], so it is not serialized",
		category: "Usage",
		defaultSeverity: DiagnosticSeverity.Warning,
		isEnabledByDefault: true,
		description: "Mark the containing type with [UhtEngineClass] or [UhtNonEngineType] so the generator produces its input cache serialization.");

	/// <summary>
	/// UHTC004: a nullable array cannot round-trip null through the cache reader's array API.
	/// </summary>
	public static readonly DiagnosticDescriptor NullableArrayNotRoundTrippable = new(
		id: "UHTC004",
		title: "Nullable array member cannot round-trip null",
		messageFormat: "Member '{0}' has type '{1}' and is a nullable array, which UhtInputCacheReader.ReadOptionalVariableLengthArray reads back as an empty array rather than null",
		category: "Usage",
		defaultSeverity: DiagnosticSeverity.Error,
		isEnabledByDefault: true,
		description: "Use a nullable List<T> instead, which round-trips null through ReadOptionalList, or make the array non-nullable.");
#pragma warning restore RS2008
}

/// <summary>
/// A diagnostic about a single marked member, carried out of the transform so the incremental pipeline
/// still caches the model.
/// </summary>
internal sealed record UhtSourceDiagnosticInfo(DiagnosticDescriptor Descriptor, LocationInfo? Location, string MemberName, string? TypeName)
	: DiagnosticInfo(Descriptor.Id, Location)
{
	/// <inheritdoc/>
	public override Diagnostic ToDiagnostic() => TypeName == null
		? Diagnostic.Create(Descriptor, ReportLocation, MemberName)
		: Diagnostic.Create(Descriptor, ReportLocation, MemberName, TypeName);
}
