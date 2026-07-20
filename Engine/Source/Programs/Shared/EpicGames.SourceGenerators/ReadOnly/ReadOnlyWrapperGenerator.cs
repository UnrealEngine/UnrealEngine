// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.SourceGenerators.Diagnostics;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Text;

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// Incremental source generator that, for each class marked with <see cref="EpicGames.SourceGenerators.Annotations.ReadOnlyWrapperAttribute"/>,
/// emits a read-only wrapper class and a matching read-only interface (and, when the source class is
/// partial, an interface implementation on the source class).
/// </summary>
[Generator(LanguageNames.CSharp)]
public sealed class ReadOnlyWrapperGenerator : IIncrementalGenerator
{
	/// <inheritdoc/>
	public void Initialize(IncrementalGeneratorInitializationContext context)
	{
		IncrementalValuesProvider<ReadOnlyWrapperToGenerate> models = context.SyntaxProvider.ForAttributeWithMetadataName(
				ReadOnlyTypeMapping.ReadOnlyWrapperAttributeName,
				predicate: static (node, _) => node is TypeDeclarationSyntax,
				transform: static (ctx, ct) => Build(ctx, ct))
			.Where(static model => model is not null)
			.Select<ReadOnlyWrapperToGenerate?, ReadOnlyWrapperToGenerate>(static (model, _) => model!);

		context.RegisterSourceOutput(models, static (spc, model) => Execute(spc, model));
	}

	private static ReadOnlyWrapperToGenerate? Build(GeneratorAttributeSyntaxContext context, CancellationToken cancellationToken)
	{
		if (context.TargetSymbol is not INamedTypeSymbol target)
		{
			return null;
		}

		Compilation compilation = context.SemanticModel.Compilation;
		ResolvedNames names = ReadOnlyTypeMapping.ResolveNames(target);

		INamedTypeSymbol? wrappedBase = ReadOnlyTypeMapping.FindWrappedBase(target);
		string? baseWrapperFqn = null;
		string? baseInterfaceFqn = null;
		if (wrappedBase != null)
		{
			ResolvedNames baseNames = ReadOnlyTypeMapping.ResolveNames(wrappedBase);
			baseWrapperFqn = Qualify(baseNames.WrapperNamespace, baseNames.WrapperName);
			baseInterfaceFqn = Qualify(baseNames.InterfaceNamespace, baseNames.InterfaceName);
		}

		string wrapperFqn = Qualify(names.WrapperNamespace, names.WrapperName);
		string interfaceFqn = Qualify(names.InterfaceNamespace, names.InterfaceName);

		// Collect the handwritten members already declared on the user's partial wrapper. These are not
		// re-generated, but they are surfaced on the interface.
		string wrapperMetadataName = (names.WrapperNamespace.Length == 0 ? "" : names.WrapperNamespace + ".") + names.WrapperName;
		INamedTypeSymbol? wrapperSymbol = compilation.GetTypeByMetadataName(wrapperMetadataName);
		HashSet<string> handWrittenNames = [];
		List<ReadOnlyHandWrittenMember> handWrittenMembers = [];
		if (wrapperSymbol != null)
		{
			foreach (IPropertySymbol property in wrapperSymbol.GetMembers().OfType<IPropertySymbol>())
			{
				if (property.IsStatic || property.IsIndexer || property.DeclaredAccessibility != Accessibility.Public || property.GetMethod == null)
				{
					continue;
				}
				handWrittenNames.Add(property.Name);
				string type = ReadOnlyTypeMapping.Fq(property.Type);
				(bool isObsolete, string? obsoleteMessage, bool obsoleteIsError) = ReadObsolete(property);
				handWrittenMembers.Add(new(
					property.Name,
					type,
					isObsolete,
					obsoleteMessage,
					obsoleteIsError,
					TargetHasMatchingMember(target, property.Name, type),
					ExtractDocumentation(property, compilation, cancellationToken)));
			}
		}

		List<ReadOnlyPropertyModel> autoProperties = [];
		List<DiagnosticInfo> diagnostics = [];
		foreach (IPropertySymbol property in GetPropertiesToWrap(target, wrappedBase != null, cancellationToken))
		{
			if (handWrittenNames.Contains(property.Name))
			{
				continue; // The user overrode this property by hand on the wrapper.
			}

			ReadOnlyPropertyMapping mapping = ReadOnlyTypeMapping.Map(property, compilation);
			(bool isObsolete, string? obsoleteMessage, bool obsoleteIsError) = ReadObsolete(property);
			autoProperties.Add(new(
				property.Name,
				mapping.ReadOnlyType,
				mapping.TransformFormat,
				mapping.NeedsExplicitImpl,
				mapping.IsWrappedSubObject,
				isObsolete,
				obsoleteMessage,
				obsoleteIsError,
				ExtractDocumentation(property, compilation, cancellationToken)));

			foreach (ITypeSymbol exposed in mapping.ExposedTypes)
			{
				if (!MutabilityAnalyzer.IsProvablyReadOnly(exposed))
				{
					diagnostics.Add(new MutabilityDiagnosticInfo(
						LocationInfo.From(property),
						exposed.ToDisplayString(),
						property.Name));
				}
			}
		}

		string sourceNamespace = target.ContainingNamespace.IsGlobalNamespace ? "" : target.ContainingNamespace.ToDisplayString();

		return new(
			HintName: Sanitize(target.ToDisplayString()) + ".ReadOnly.g.cs",
			SourceFqn: target.ToDisplayString(ReadOnlyTypeMapping.FullyQualifiedFormat),
			SourceNamespace: sourceNamespace,
			SourceTypeKeyword: TypeKeyword(target),
			SourceName: target.Name,
			SourceIsPartial: IsPartial(target, cancellationToken),
			Accessibility: AccessibilityKeyword(target),
			WrapperNamespace: names.WrapperNamespace,
			WrapperName: names.WrapperName,
			WrapperFqn: wrapperFqn,
			InterfaceNamespace: names.InterfaceNamespace,
			InterfaceName: names.InterfaceName,
			InterfaceFqn: interfaceFqn,
			BaseWrapperFqn: baseWrapperFqn,
			BaseInterfaceFqn: baseInterfaceFqn,
			AutoProperties: new([.. autoProperties]),
			HandWrittenMembers: new([.. handWrittenMembers]),
			Diagnostics: new([.. diagnostics]));
	}

	private static void Execute(SourceProductionContext context, ReadOnlyWrapperToGenerate model)
	{
		foreach (DiagnosticInfo diagnostic in model.Diagnostics)
		{
			context.ReportDiagnostic(diagnostic.ToDiagnostic());
		}

		context.AddSource(model.HintName, SourceText.From(ReadOnlySourceEmitter.Emit(model), Encoding.UTF8));
	}

	private static IEnumerable<IPropertySymbol> GetPropertiesToWrap(INamedTypeSymbol source, bool hasWrappedBase, CancellationToken cancellationToken)
	{
		IEnumerable<IPropertySymbol> candidates;
		if (hasWrappedBase)
		{
			// The base wrapper already exposes inherited members. Only wrap this type's own newly-declared
			// properties; overrides are covered by the base wrapper (its getter dispatches virtually to the
			// override at runtime), so re-wrapping them here would just hide the base member (CS0108).
			candidates = source.GetMembers().OfType<IPropertySymbol>().Where(static property => !property.IsOverride);
		}
		else
		{
			HashSet<string> seen = [];
			List<IPropertySymbol> ordered = [];
			for (INamedTypeSymbol? current = source; current != null && current.SpecialType != SpecialType.System_Object; current = current.BaseType)
			{
				cancellationToken.ThrowIfCancellationRequested();
				foreach (IPropertySymbol property in current.GetMembers().OfType<IPropertySymbol>())
				{
					if (seen.Add(property.Name))
					{
						ordered.Add(property);
					}
				}
			}
			candidates = ordered;
		}

		foreach (IPropertySymbol property in candidates)
		{
			if (property.DeclaredAccessibility == Accessibility.Public
			    && property is { IsStatic: false, IsIndexer: false, GetMethod.DeclaredAccessibility: Accessibility.Public }
			    && !ReadOnlyTypeMapping.HasIgnoreAttribute(property))
			{
				yield return property;
			}
		}
	}

	private static bool TargetHasMatchingMember(INamedTypeSymbol target, string name, string typeDisplay)
	{
		for (INamedTypeSymbol? current = target; current != null && current.SpecialType != SpecialType.System_Object; current = current.BaseType)
		{
			foreach (IPropertySymbol property in current.GetMembers(name).OfType<IPropertySymbol>())
			{
				if (!property.IsStatic && property is { DeclaredAccessibility: Accessibility.Public, GetMethod: not null } && ReadOnlyTypeMapping.Fq(property.Type) == typeDisplay)
				{
					return true;
				}
			}
		}
		return false;
	}

	private static (bool, string?, bool) ReadObsolete(ISymbol symbol)
	{
		foreach (AttributeData attribute in symbol.GetAttributes())
		{
			if (attribute.AttributeClass?.ToDisplayString() != "System.ObsoleteAttribute")
			{
				continue;
			}
			string? message = attribute.ConstructorArguments.Length > 0 ? attribute.ConstructorArguments[0].Value as string : null;
			bool isError = attribute.ConstructorArguments.Length > 1 && attribute.ConstructorArguments[1].Value is true;
			return (true, message, isError);
		}
		return (false, null, false);
	}

	/// <summary>
	/// Extracts the documentation-comment trivia (the <c>///</c> lines) from a member, with any crefs
	/// resolved to their fully-qualified documentation-id form (e.g. <c>cref="T:Some.Type"</c>) so they
	/// resolve in the generated file, and each line normalised to start at <c>///</c>. Returns null when
	/// the member has no doc comment.
	/// </summary>
	private static string? ExtractDocumentation(ISymbol symbol, Compilation compilation, CancellationToken cancellationToken)
	{
		foreach (SyntaxReference reference in symbol.DeclaringSyntaxReferences)
		{
			foreach (SyntaxTrivia trivia in reference.GetSyntax(cancellationToken).GetLeadingTrivia())
			{
				if (!trivia.IsKind(SyntaxKind.SingleLineDocumentationCommentTrivia) && !trivia.IsKind(SyntaxKind.MultiLineDocumentationCommentTrivia))
				{
					continue;
				}

				string text = trivia.GetStructure() is DocumentationCommentTriviaSyntax structure
					? QualifyCrefs(structure, compilation, cancellationToken)
					: trivia.ToFullString();
				return NormalizeDocumentation(text);
			}
		}
		return null;
	}

	/// <summary>
	/// Rewrites every resolvable <c>cref</c> in a doc comment to its documentation-id form, which the
	/// compiler accepts verbatim (no CS1574) regardless of which usings are in scope.
	/// </summary>
	private static string QualifyCrefs(DocumentationCommentTriviaSyntax structure, Compilation compilation, CancellationToken cancellationToken)
	{
		string text = structure.ToFullString();
		int baseOffset = structure.FullSpan.Start;

		SemanticModel? semanticModel = null;
		List<(int Start, int Length, string Replacement)> edits = [];
		foreach (XmlCrefAttributeSyntax crefAttribute in structure.DescendantNodes().OfType<XmlCrefAttributeSyntax>())
		{
			semanticModel ??= compilation.GetSemanticModel(structure.SyntaxTree);
			string? id = semanticModel.GetSymbolInfo(crefAttribute.Cref, cancellationToken).Symbol?.GetDocumentationCommentId();
			if (id is not null)
			{
				edits.Add((crefAttribute.Cref.SpanStart - baseOffset, crefAttribute.Cref.Span.Length, id));
			}
		}

		if (edits.Count == 0)
		{
			return text;
		}

		StringBuilder builder = new(text);
		foreach ((int start, int length, string replacement) in edits.OrderByDescending(edit => edit.Start))
		{
			builder.Remove(start, length);
			builder.Insert(start, replacement);
		}
		return builder.ToString();
	}

	private static string? NormalizeDocumentation(string raw)
	{
		StringBuilder builder = new();
		foreach (string line in raw.Replace("\r\n", "\n").Split('\n'))
		{
			string trimmed = line.Trim();
			if (trimmed.Length > 0)
			{
				builder.Append(trimmed).Append('\n');
			}
		}
		return builder.Length == 0 ? null : builder.ToString().TrimEnd('\n');
	}

	private static bool IsPartial(INamedTypeSymbol type, CancellationToken cancellationToken)
	{
		foreach (SyntaxReference reference in type.DeclaringSyntaxReferences)
		{
			if (reference.GetSyntax(cancellationToken) is TypeDeclarationSyntax declaration && declaration.Modifiers.Any(SyntaxKind.PartialKeyword))
			{
				return true;
			}
		}
		return false;
	}

	private static string TypeKeyword(INamedTypeSymbol type)
	{
		if (type.IsRecord)
		{
			return type.IsValueType ? "record struct" : "record";
		}
		return type.IsValueType ? "struct" : "class";
	}

	private static string AccessibilityKeyword(INamedTypeSymbol type) => type.DeclaredAccessibility switch
	{
		Accessibility.Internal => "internal",
		_ => "public",
	};

	private static string Qualify(string @namespace, string name) => "global::" + (@namespace.Length == 0 ? "" : @namespace + ".") + name;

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
