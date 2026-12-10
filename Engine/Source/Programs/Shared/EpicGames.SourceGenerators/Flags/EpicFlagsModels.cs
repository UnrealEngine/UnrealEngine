// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.SourceGenerators.Annotations;
using EpicGames.SourceGenerators.Diagnostics;
using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.Flags;

/// <summary>
/// Names used by <see cref="EpicFlagsGenerator"/>.
/// </summary>
internal static class EpicFlagsNames
{
	private const string AnnotationsNamespace = "EpicGames.SourceGenerators.Annotations";

	/// <summary>Metadata name of the enum marker attribute. Named via nameof so it cannot drift.</summary>
	public const string EpicFlagsAttributeName = AnnotationsNamespace + "." + nameof(EpicFlagsAttribute);

	/// <summary>Metadata name of the system flags attribute.</summary>
	public const string FlagsAttributeName = "System.FlagsAttribute";

	/// <summary>Suffix appended to the enum name to form the extensions class name.</summary>
	public const string ExtensionsSuffix = "Extensions";
}

/// <summary>
/// The fully-resolved description of one flags enumeration. Value-equatable so the pipeline caches it.
/// </summary>
/// <param name="HintName">Generated source file hint name</param>
/// <param name="Namespace">Namespace of the enumeration, or empty for the global namespace</param>
/// <param name="AccessibilityKeyword">Accessibility of the generated extensions class</param>
/// <param name="ExtensionsName">Name of the generated extensions class</param>
/// <param name="FullyQualifiedEnumName">Fully qualified name of the enumeration</param>
/// <param name="Diagnostics">Diagnostics to report</param>
internal sealed record EpicFlagsToGenerate(
	string HintName,
	string Namespace,
	string AccessibilityKeyword,
	string ExtensionsName,
	string FullyQualifiedEnumName,
	EquatableArray<DiagnosticInfo> Diagnostics)
{
	/// <summary>
	/// Returns true if a source file needs to be generated
	/// </summary>
	public bool NeedsSource => FullyQualifiedEnumName.Length > 0;
}

/// <summary>
/// Diagnostics reported by <see cref="EpicFlagsGenerator"/>.
/// </summary>
internal static class EpicFlagsDiagnostics
{
#pragma warning disable RS2008 // Enable analyzer release tracking
	/// <summary>
	/// EPFL001: the enumeration cannot be named from a namespace scoped extension class.
	/// </summary>
	public static readonly DiagnosticDescriptor EnumNotExtendable = new(
		id: "EPFL001",
		title: "Flags enumeration cannot be extended",
		messageFormat: "Enumeration '{0}' is marked [EpicFlags] but {1}, so its extensions cannot be generated",
		category: "Usage",
		defaultSeverity: DiagnosticSeverity.Error,
		isEnabledByDefault: true,
		description: "Extension members must be declared in a top level, non-generic static class, so the enumeration must be accessible from its namespace and must not be nested in a generic type.");

	/// <summary>
	/// EPFL002: the enumeration is marked [EpicFlags] but not [Flags].
	/// </summary>
	public static readonly DiagnosticDescriptor MissingFlagsAttribute = new(
		id: "EPFL002",
		title: "Flags enumeration is missing [Flags]",
		messageFormat: "Enumeration '{0}' is marked [EpicFlags] but not [Flags]",
		category: "Usage",
		defaultSeverity: DiagnosticSeverity.Warning,
		isEnabledByDefault: true,
		description: "Add [Flags] to the enumeration so that it is treated as a bit field by the runtime and tooling.");
#pragma warning restore RS2008
}

/// <summary>
/// A diagnostic about a marked enumeration, carried out of the transform so the incremental pipeline
/// still caches the model.
/// </summary>
internal sealed record EpicFlagsDiagnosticInfo(DiagnosticDescriptor Descriptor, LocationInfo? Location, string EnumName, string? Reason)
	: DiagnosticInfo(Descriptor.Id, Location)
{
	/// <inheritdoc/>
	public override Diagnostic ToDiagnostic() => Reason == null
		? Diagnostic.Create(Descriptor, ReportLocation, EnumName)
		: Diagnostic.Create(Descriptor, ReportLocation, EnumName, Reason);
}
