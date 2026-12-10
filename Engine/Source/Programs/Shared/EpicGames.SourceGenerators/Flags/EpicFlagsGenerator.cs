// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.SourceGenerators.Diagnostics;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Text;

namespace EpicGames.SourceGenerators.Flags;

/// <summary>
/// Incremental source generator that writes the flag testing extensions for each enumeration marked
/// with the EpicFlags attribute.
/// </summary>
[Generator(LanguageNames.CSharp)]
public sealed class EpicFlagsGenerator : IIncrementalGenerator
{
	/// <inheritdoc/>
	public void Initialize(IncrementalGeneratorInitializationContext context)
	{
		IncrementalValuesProvider<EpicFlagsToGenerate> provider = context.SyntaxProvider.ForAttributeWithMetadataName(
				EpicFlagsNames.EpicFlagsAttributeName,
				predicate: static (node, _) => node is EnumDeclarationSyntax,
				transform: static (ctx, _) => Build(ctx))
			.Where(static model => model is not null)
			.Select<EpicFlagsToGenerate?, EpicFlagsToGenerate>(static (model, _) => model!);

		context.RegisterSourceOutput(provider, static (spc, model) => Execute(spc, model));
	}

	private static EpicFlagsToGenerate? Build(GeneratorAttributeSyntaxContext context)
	{
		if (context.TargetSymbol is not INamedTypeSymbol { TypeKind: TypeKind.Enum } target)
		{
			return null;
		}

		List<DiagnosticInfo> diagnostics = [];
		LocationInfo? location = LocationInfo.From(target);

		if (!target.HasAttribute(EpicFlagsNames.FlagsAttributeName))
		{
			diagnostics.Add(new EpicFlagsDiagnosticInfo(EpicFlagsDiagnostics.MissingFlagsAttribute, location, target.Name, null));
		}

		string? accessibilityKeyword = GetAccessibilityKeyword(target, out string? reason);
		if (accessibilityKeyword == null)
		{
			diagnostics.Add(new EpicFlagsDiagnosticInfo(EpicFlagsDiagnostics.EnumNotExtendable, location, target.Name, reason));
		}

		return new(
			HintName: Sanitize(target.ToDisplayString()) + ".EpicFlags.g.cs",
			Namespace: target.ContainingNamespace.IsGlobalNamespace ? "" : target.ContainingNamespace.ToDisplayString(),
			AccessibilityKeyword: accessibilityKeyword ?? "",
			ExtensionsName: target.Name + EpicFlagsNames.ExtensionsSuffix,
			FullyQualifiedEnumName: accessibilityKeyword != null ? target.FullyQualifiedName : "",
			Diagnostics: new([.. diagnostics]));
	}

	private static void Execute(SourceProductionContext context, EpicFlagsToGenerate model)
	{
		foreach (DiagnosticInfo diagnostic in model.Diagnostics)
		{
			context.ReportDiagnostic(diagnostic.ToDiagnostic());
		}

		if (model.NeedsSource)
		{
			context.AddSource(model.HintName, SourceText.From(EpicFlagsEmitter.Emit(model), Encoding.UTF8));
		}
	}

	/// <summary>
	/// The accessibility of the generated extensions class, which is the effective accessibility of the
	/// enumeration. Returns null if the enumeration can not be named from a top level class.
	/// </summary>
	private static string? GetAccessibilityKeyword(INamedTypeSymbol target, out string? reason)
	{
		bool isPublic = true;
		for (INamedTypeSymbol? current = target; current != null; current = current.ContainingType)
		{
			if (!SymbolEqualityComparer.Default.Equals(current, target) && current.IsGenericType)
			{
				reason = $"it is nested in the generic type '{current.Name}'";
				return null;
			}

			switch (current.DeclaredAccessibility)
			{
				case Accessibility.Public:
					break;

				case Accessibility.Internal:
				case Accessibility.ProtectedOrInternal:
					isPublic = false;
					break;

				default:
					reason = SymbolEqualityComparer.Default.Equals(current, target) ? "it is not public or internal" : $"its containing type '{current.Name}' is not public or internal";
					return null;
			}
		}

		reason = null;
		return isPublic ? "public" : "internal";
	}

	private static string Sanitize(string value)
	{
		StringBuilder builder = new(value.Length);
		foreach (char ch in value)
		{
			builder.Append(Char.IsLetterOrDigit(ch) ? ch : '_');
		}
		return builder.ToString();
	}
}
