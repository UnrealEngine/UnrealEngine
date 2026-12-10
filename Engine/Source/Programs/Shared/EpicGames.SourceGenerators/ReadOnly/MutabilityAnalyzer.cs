// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// Classifies whether a type exposed through a get-only wrapper property is provably read-only. C# can't
/// guarantee deep immutability, so this is a shallow public-surface check that catches the common cases:
/// public setters and public mutable fields.
/// </summary>
internal static class MutabilityAnalyzer
{
#pragma warning disable RS2008 // Enable analyzer release tracking
	public static readonly DiagnosticDescriptor InteriorMutability = new(
		id: "EPICROW001",
		title: "Exposed type is not read-only",
		messageFormat: "Type '{0}' exposed by property '{1}' is mutable (it has a public setter or public mutable field), so the generated read-only wrapper does not prevent callers from mutating it",
		category: "Design",
		defaultSeverity: DiagnosticSeverity.Warning,
		isEnabledByDefault: true,
		description: "A get-only wrapper property whose type is itself mutable leaks mutability. Expose an immutable type, mark the type with [ReadOnlyWrapper], or exclude the property with [ReadOnlyWrapperIgnore].");
#pragma warning restore RS2008

	public static bool IsProvablyReadOnly(ITypeSymbol type)
	{
		// Strip Nullable<T>.
		if (type is INamedTypeSymbol { OriginalDefinition.SpecialType: SpecialType.System_Nullable_T } nullable)
		{
			type = nullable.TypeArguments[0];
		}

		// Primitives, string, decimal, void, object, etc.
		if (type.SpecialType != SpecialType.None)
		{
			return true;
		}

		switch (type.TypeKind)
		{
			case TypeKind.Enum:
			case TypeKind.Delegate:
			case TypeKind.Pointer:
			case TypeKind.TypeParameter: // Unconstrained generics can't be analysed; don't flag them.
				return true;
		}

		if (type is not INamedTypeSymbol named)
		{
			return false;
		}

		string fullName = named.OriginalDefinition.ToDisplayString();
		if (s_knownImmutableTypes.Contains(fullName))
		{
			return true;
		}

		// readonly struct guarantees no instance state can be mutated post-construction.
		return named is { IsReadOnly: true, IsValueType: true } || HasImmutablePublicSurface(named);

		// Arrays are mutable; everything else unknown -> not provably read-only.
	}

	/// <summary>Known-immutable BCL types that have no usable read-only attribute but are safe to expose.</summary>
	private static readonly HashSet<string> s_knownImmutableTypes =
	[
		"System.DateTime",
		"System.DateTimeOffset",
		"System.TimeSpan",
		"System.Guid",
		"System.Uri",
		"System.Version",
		"System.Type",
		"System.DateOnly",
		"System.TimeOnly",
		"System.Numerics.BigInteger",
	];

	private static bool HasImmutablePublicSurface(INamedTypeSymbol type)
	{
		for (INamedTypeSymbol? current = type; current != null && current.SpecialType != SpecialType.System_Object; current = current.BaseType)
		{
			foreach (ISymbol member in current.GetMembers())
			{
				if (member.IsStatic || member.DeclaredAccessibility != Accessibility.Public)
				{
					continue;
				}

				if (member is IPropertySymbol { IsIndexer: false } property)
				{
					IMethodSymbol? setter = property.SetMethod;
					if (setter is { DeclaredAccessibility: Accessibility.Public, IsInitOnly: false })
					{
						return false;
					}
				}
				else if (member is IFieldSymbol { IsReadOnly: false, IsConst: false, AssociatedSymbol: null })
				{
					return false;
				}
			}
		}
		return true;
	}
}
