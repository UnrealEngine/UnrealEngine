// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Immutable;
using EpicGames.SourceGenerators.Annotations;
using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// Maps wrapped-property types to their read-only forms and resolves wrapper/interface names.
/// </summary>
internal static class ReadOnlyTypeMapping
{
	/// <summary>
	/// The placeholder for the underlying value expression in <see cref="ReadOnlyPropertyMapping.TransformFormat"/>.
	/// </summary>
	public const string UnderlyingToken = "$U$";

	/// <summary>
	/// Metadata name of the marker attribute. The type name comes from nameof so it never drifts.
	/// </summary>
	public const string ReadOnlyWrapperAttributeName = AnnotationsNamespace + "." + nameof(ReadOnlyWrapperAttribute);

	/// <summary>Fully-qualified display, including nullable reference annotations and language keyword aliases.</summary>
	public static readonly SymbolDisplayFormat FullyQualifiedFormat = SymbolDisplayFormat.FullyQualifiedFormat
		.WithMiscellaneousOptions(
			SymbolDisplayMiscellaneousOptions.IncludeNullableReferenceTypeModifier
			| SymbolDisplayMiscellaneousOptions.UseSpecialTypes);

	public static string Fq(ITypeSymbol type) => type.ToDisplayString(FullyQualifiedFormat);

	public static bool HasIgnoreAttribute(ISymbol symbol)
	{
		foreach (AttributeData attribute in symbol.GetAttributes())
		{
			if (attribute.AttributeClass?.ToDisplayString() == ReadOnlyWrapperIgnoreAttributeName)
			{
				return true;
			}
		}
		return false;
	}

	/// <summary>
	/// The nearest base type of <paramref name="type"/> that is itself marked with the wrapper attribute,
	/// or null if none. Used to chain wrapper inheritance.
	/// </summary>
	public static INamedTypeSymbol? FindWrappedBase(INamedTypeSymbol type)
	{
		for (INamedTypeSymbol? baseType = type.BaseType; baseType != null && baseType.SpecialType != SpecialType.System_Object; baseType = baseType.BaseType)
		{
			if (HasReadOnlyWrapperAttribute(baseType))
			{
				return baseType;
			}
		}
		return null;
	}

	/// <summary>
	/// Resolves the wrapper and interface names/namespaces for a marked type, honouring the optional
	/// overrides on its <see cref="ReadOnlyWrapperAttribute"/>.
	/// </summary>
	public static ResolvedNames ResolveNames(INamedTypeSymbol type)
	{
		string? nameOverride = null;
		string? namespaceOverride = null;
		string? interfaceNameOverride = null;
		string? interfaceNamespaceOverride = null;

		foreach (AttributeData attribute in type.GetAttributes())
		{
			if (attribute.AttributeClass?.ToDisplayString() != ReadOnlyWrapperAttributeName)
			{
				continue;
			}
			foreach (KeyValuePair<string, TypedConstant> arg in attribute.NamedArguments)
			{
				string? value = arg.Value.Value as string;
				switch (arg.Key)
				{
					case nameof(ReadOnlyWrapperAttribute.Name): nameOverride = value; break;
					case nameof(ReadOnlyWrapperAttribute.Namespace): namespaceOverride = value; break;
					case nameof(ReadOnlyWrapperAttribute.InterfaceName): interfaceNameOverride = value; break;
					case nameof(ReadOnlyWrapperAttribute.InterfaceNamespace): interfaceNamespaceOverride = value; break;
				}
			}
		}

		string sourceNamespace = type.ContainingNamespace.IsGlobalNamespace ? "" : type.ContainingNamespace.ToDisplayString();
		string wrapperName = String.IsNullOrEmpty(nameOverride) ? $"ReadOnly{type.Name}" : nameOverride!;
		string wrapperNamespace = namespaceOverride ?? sourceNamespace;
		string interfaceName = String.IsNullOrEmpty(interfaceNameOverride) ? $"I{wrapperName}" : interfaceNameOverride!;
		string interfaceNamespace = interfaceNamespaceOverride ?? wrapperNamespace;

		return new(wrapperNamespace, wrapperName, interfaceNamespace, interfaceName);
	}

	/// <summary>
	/// Maps a property's type to its read-only equivalent and getter transform.
	/// </summary>
	public static ReadOnlyPropertyMapping Map(IPropertySymbol property, Compilation compilation)
	{
		ITypeSymbol type = property.Type;
		bool nullableRef = type is { IsReferenceType: true, NullableAnnotation: NullableAnnotation.Annotated };
		string nullableSuffix = nullableRef ? "?" : "";

		// Single-dimension arrays -> IReadOnlyList<T>.
		if (type is IArrayTypeSymbol { Rank: 1 } array)
		{
			return Collection($"global::System.Collections.Generic.IReadOnlyList<{Fq(array.ElementType)}>{nullableSuffix}", array.ElementType);
		}

		if (type is INamedTypeSymbol { IsGenericType: true } named)
		{
			INamedTypeSymbol definition = named.ConstructedFrom;
			ImmutableArray<ITypeSymbol> args = named.TypeArguments;

			if (Matches(definition, compilation, "System.Collections.Generic.List`1"))
			{
				return Collection($"global::System.Collections.Generic.IReadOnlyList<{Fq(args[0])}>{nullableSuffix}", args[0]);
			}
			if (Matches(definition, compilation, "System.Collections.Generic.HashSet`1") || Matches(definition, compilation, "System.Collections.Generic.SortedSet`1"))
			{
				return Collection($"global::System.Collections.Generic.IReadOnlySet<{Fq(args[0])}>{nullableSuffix}", args[0]);
			}
			if (Matches(definition, compilation, "System.Collections.Generic.Dictionary`2"))
			{
				ITypeSymbol key = args[0];
				ITypeSymbol value = args[1];
				if (TryGetCollectionElement(value, compilation, out ITypeSymbol? valueElement))
				{
					// Dictionary<K, HashSet<V>> -> IReadOnlyDictionary<K, IEnumerable<V>>, projecting each value
					// and preserving the source dictionary's key comparer.
					string readOnlyType = $"global::System.Collections.Generic.IReadOnlyDictionary<{Fq(key)}, global::System.Collections.Generic.IEnumerable<{Fq(valueElement!)}>>{nullableSuffix}";
					string toDictionary = $"global::System.Linq.Enumerable.ToDictionary({UnderlyingToken}, __kvp => __kvp.Key, __kvp => (global::System.Collections.Generic.IEnumerable<{Fq(valueElement!)}>)__kvp.Value, {UnderlyingToken}.Comparer)";
					string transform = nullableRef ? $"{UnderlyingToken} is null ? null : {toDictionary}" : toDictionary;
					return new(readOnlyType, transform, true, [key, valueElement!], false);
				}
				return Collection($"global::System.Collections.Generic.IReadOnlyDictionary<{Fq(key)}, {Fq(value)}>{nullableSuffix}", key, value);
			}
		}

		// A property whose type is itself wrapped -> expose its read-only wrapper.
		if (type is INamedTypeSymbol wrappedType && HasReadOnlyWrapperAttribute(wrappedType))
		{
			ResolvedNames names = ResolveNames(wrappedType);
			string wrapperFqn = "global::" + (names.WrapperNamespace.Length == 0 ? "" : names.WrapperNamespace + ".") + names.WrapperName;
			string transform = nullableRef
				? $"{UnderlyingToken} is null ? null : new {wrapperFqn}({UnderlyingToken})"
				: $"new {wrapperFqn}({UnderlyingToken})";
			return new(wrapperFqn + nullableSuffix, transform, true, [], true);
		}

		// Pass-through. The exposed type is the property type itself (checked for interior mutability).
		return new(Fq(type), UnderlyingToken, false, [type], false);
	}

	/// <summary>
	/// Namespace of the annotation attributes (whose source is shared into this project).
	/// </summary>
	private const string AnnotationsNamespace = "EpicGames.SourceGenerators.Annotations";

	/// <summary>Metadata name of the ignore attribute.</summary>
	private const string ReadOnlyWrapperIgnoreAttributeName = AnnotationsNamespace + "." + nameof(ReadOnlyWrapperIgnoreAttribute);

	private static bool HasReadOnlyWrapperAttribute(ISymbol symbol)
	{
		foreach (AttributeData attribute in symbol.GetAttributes())
		{
			if (attribute.AttributeClass?.ToDisplayString() == ReadOnlyWrapperAttributeName)
			{
				return true;
			}
		}
		return false;
	}

	private static ReadOnlyPropertyMapping Collection(string readOnlyType, params ITypeSymbol[] exposedTypes)
		=> new(readOnlyType, UnderlyingToken, true, [.. exposedTypes], false);

	private static bool TryGetCollectionElement(ITypeSymbol type, Compilation compilation, out ITypeSymbol? element)
	{
		if (type is IArrayTypeSymbol { Rank: 1 } array)
		{
			element = array.ElementType;
			return true;
		}
		if (type is INamedTypeSymbol { IsGenericType: true } named)
		{
			INamedTypeSymbol definition = named.ConstructedFrom;
			if (Matches(definition, compilation, "System.Collections.Generic.List`1")
				|| Matches(definition, compilation, "System.Collections.Generic.HashSet`1")
				|| Matches(definition, compilation, "System.Collections.Generic.SortedSet`1"))
			{
				element = named.TypeArguments[0];
				return true;
			}
		}
		element = null;
		return false;
	}

	private static bool Matches(INamedTypeSymbol definition, Compilation compilation, string metadataName)
	{
		INamedTypeSymbol? known = compilation.GetTypeByMetadataName(metadataName);
		return known != null && SymbolEqualityComparer.Default.Equals(definition.OriginalDefinition, known);
	}
}
