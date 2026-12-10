// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.CodeAnalysis;

#pragma warning disable IDE0052 // Private member 'RoslynExtensions.s_fullyQualifiedFormat' can be removed as the value assigned to it is never read

namespace EpicGames.SourceGenerators;
internal static class RoslynExtensions
{
	/// <summary>Fully-qualified display with language keyword aliases, and no nullable annotations.</summary>
	private static readonly SymbolDisplayFormat s_fullyQualifiedFormat = SymbolDisplayFormat.FullyQualifiedFormat
		.WithMiscellaneousOptions(SymbolDisplayMiscellaneousOptions.UseSpecialTypes);

	/// <summary>Fully-qualified display with language keyword aliases, and nullable annotations.</summary>
	private static readonly SymbolDisplayFormat s_nullableFullyQualifiedFormat = SymbolDisplayFormat.FullyQualifiedFormat
		.WithMiscellaneousOptions(SymbolDisplayMiscellaneousOptions.IncludeNullableReferenceTypeModifier | SymbolDisplayMiscellaneousOptions.UseSpecialTypes);

	extension(ITypeSymbol type)
	{
		public string FullyQualifiedName => type.ToDisplayString(s_fullyQualifiedFormat);

		public string NullableFullyQualifiedName => type.ToDisplayString(s_nullableFullyQualifiedFormat);

		public bool IsOriginalDefinitionOfType(ISymbol? expected) => expected != null && SymbolEqualityComparer.Default.Equals(type.OriginalDefinition, expected);

		public bool DerivesFrom(INamedTypeSymbol baseType)
		{
			for (ITypeSymbol? current = type; current != null; current = current.BaseType)
			{
				if (current.IsOriginalDefinitionOfType(baseType))
				{
					return true;
				}
			}
			return false;
		}
		public string TypeKeyword
		{
			get
			{
				if (type.IsRecord)
				{
					return type.IsValueType ? "record struct" : "record";
				}
				return type.IsValueType ? "struct" : "class";
			}
		}
	}

	extension(ISymbol symbol)
	{
		public AttributeData? FindAttribute(string attributeClassName) => 
			symbol.GetAttributes().FirstOrDefault(x => x.AttributeClass?.ToDisplayString() == attributeClassName);

		public bool HasAttribute(string attributeClassName) => 
			symbol.FindAttribute(attributeClassName) != null;

		public string AccessibilityKeyword => symbol.DeclaredAccessibility switch
		{
			Accessibility.Internal => "internal",
			_ => "public",
		};
	}
}
