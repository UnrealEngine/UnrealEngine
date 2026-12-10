// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.SourceGenerators.Diagnostics;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Text;

namespace EpicGames.SourceGenerators.Uht;

/// <summary>
/// Incremental source generator that writes boilerplate UHT code for each type marked with EpicEngineType attribute.
/// </summary>
[Generator(LanguageNames.CSharp)]
public sealed class UhtSourceGenerator : IIncrementalGenerator
{
	/// <inheritdoc/>
	public void Initialize(IncrementalGeneratorInitializationContext context)
	{
		{
			IncrementalValuesProvider<UhtTypeToGenerate> provider = context.SyntaxProvider.ForAttributeWithMetadataName(
					UhtSourceGeneratorMappings.NonEngineTypeAttributeName,
					predicate: static (node, _) => node is TypeDeclarationSyntax,
					transform: static (ctx, ct) => Build(ctx, UhtSourceType.NonEngineType, ct))
				.Where(static model => model is not null)
				.Select<UhtTypeToGenerate?, UhtTypeToGenerate>(static (model, _) => model!);

			context.RegisterSourceOutput(provider, static (spc, model) => Execute(spc, model));
		}

		{
			IncrementalValuesProvider<UhtTypeToGenerate> provider = context.SyntaxProvider.ForAttributeWithMetadataName(
					UhtSourceGeneratorMappings.EngineClassAttributeName,
					predicate: static (node, _) => node is TypeDeclarationSyntax,
					transform: static (ctx, ct) => Build(ctx, UhtSourceType.EngineClass, ct))
				.Where(static model => model is not null)
				.Select<UhtTypeToGenerate?, UhtTypeToGenerate>(static (model, _) => model!);

			context.RegisterSourceOutput(provider, static (spc, model) => Execute(spc, model));
		}

		// Catch members that opted in on a type that never did, so the annotation is not silently ignored.
		IncrementalValuesProvider<DiagnosticInfo> orphans = context.SyntaxProvider.ForAttributeWithMetadataName(
				UhtSourceGeneratorMappings.ElementAttributeName,
				predicate: static (node, _) => node is MemberDeclarationSyntax or VariableDeclaratorSyntax,
				transform: static (ctx, _) => FindOrphanedMember(ctx))
			.Where(static diagnostic => diagnostic is not null)
			.Select<DiagnosticInfo?, DiagnosticInfo>(static (diagnostic, _) => diagnostic!);

		context.RegisterSourceOutput(orphans, static (spc, diagnostic) => spc.ReportDiagnostic(diagnostic.ToDiagnostic()));
	}

	private static DiagnosticInfo? FindOrphanedMember(GeneratorAttributeSyntaxContext context)
	{
		ISymbol symbol = context.TargetSymbol;
		if (symbol.ContainingType == null ||
			symbol.ContainingType.HasAttribute(UhtSourceGeneratorMappings.NonEngineTypeAttributeName) ||
			symbol.ContainingType.HasAttribute(UhtSourceGeneratorMappings.EngineClassAttributeName))
		{
			return null;
		}
		return new UhtSourceDiagnosticInfo(UhtSourceGeneratorDiagnostics.MemberOnUnmarkedType, LocationInfo.From(symbol), symbol.Name, null);
	}

	private static UhtTypeToGenerate? Build(GeneratorAttributeSyntaxContext context, UhtSourceType sourceType, CancellationToken cancellationToken)
	{
		if (context.TargetSymbol is not INamedTypeSymbol target)
		{
			return null;
		}

		Compilation compilation = context.SemanticModel.Compilation;
		UhtSourceContext uht = new(compilation);
		if (uht.Reader == null || uht.Writer == null)
		{
			return null; // Not a UHT compilation; nothing to generate against.
		}

		bool isAbstract = false;
		if (context.TargetNode is ClassDeclarationSyntax classSyntax)
		{
			isAbstract = classSyntax.Modifiers.Any(x => x.IsKind(SyntaxKind.AbstractKeyword));
		}

		List<DiagnosticInfo> diagnostics = [];
		UhtTypeImplements implements = FindImplementations(target, sourceType, compilation, uht, cancellationToken);

		// Collect information about the type attributes
		AttributeData? engineClassAttribute = target.FindAttribute(sourceType == UhtSourceType.EngineClass ? 
			UhtSourceGeneratorMappings.EngineClassAttributeName : UhtSourceGeneratorMappings.NonEngineTypeAttributeName);
		(bool noCache, bool noClone) = CollectionAttributeSettings(engineClassAttribute);

		// For now, just disable cloning on anything but properties
		if (sourceType == UhtSourceType.EngineClass && !uht.IsProperty(target))
		{
			noClone = true;
		}

		// Input cache
		bool needsReadConstructor = !noCache && !implements.HasReadConstructor;
		bool needsWrite = !noCache && !implements.HasWrite;

		// Cloning
		bool needsCloneConstructor = !noClone && !implements.HasCloneConstructor;
		bool needsClone = (noClone || !isAbstract) && !implements.HasClone; // generate Clone method if cloning is disabled
	
		List<UhtElement> members = [];
		foreach (ISymbol member in GetMarkedMembers(target))
		{
			cancellationToken.ThrowIfCancellationRequested();

			ITypeSymbol memberType = member switch
			{
				IFieldSymbol field => field.Type,
				IPropertySymbol property => property.Type,
				_ => throw new InvalidOperationException($"Unexpected member kind {member.Kind}"),
			};

			// Only the constructor assigns, so an unassignable member is only a problem when we emit one.
			if ((needsReadConstructor || needsCloneConstructor) && !IsAssignableFromConstructor(member, target))
			{
				diagnostics.Add(new UhtSourceDiagnosticInfo(
					UhtSourceGeneratorDiagnostics.MemberNotAssignable, LocationInfo.From(member), member.Name, null));
				continue;
			}

			IUhtTypeMapping? mapping = UhtSourceGeneratorMappings.Map(memberType, uht);
			if (mapping == null)
			{
				DiagnosticDescriptor descriptor = IsNullableArray(memberType)
					? UhtSourceGeneratorDiagnostics.NullableArrayNotRoundTrippable
					: UhtSourceGeneratorDiagnostics.UnsupportedMemberType;
				diagnostics.Add(new UhtSourceDiagnosticInfo(
					descriptor, LocationInfo.From(member), member.Name, memberType.FullyQualifiedName));
				continue;
			}

			bool isProperty = uht.IsProperty(memberType);
			bool isOptional = memberType.NullableAnnotation == NullableAnnotation.Annotated;
			members.Add(new(
				Name: member.Name, 
				FullyQualifiedTypeName: memberType.FullyQualifiedName, 
				IsProperty: isProperty, 
				IsOptional: isOptional, 
				Mapping: mapping));
		}

		return new(
			HintName: Sanitize(target.ToDisplayString()) + (sourceType == UhtSourceType.EngineClass ? ".UhtEngineClass.g.cs" : ".UhtNonEngineType.g.cs"),
			Namespace: target.ContainingNamespace.IsGlobalNamespace ? "" : target.ContainingNamespace.ToDisplayString(),
			TypeKeyword: target.TypeKeyword,
			Name: target.Name,
			SourceType: sourceType,
			IsAbstract: isAbstract,
			NoCache: noCache,
			NoClone: noClone,
			NeedsReadConstructor: needsReadConstructor,
			NeedsCloneConstructor: needsCloneConstructor,
			NeedsWrite: needsWrite,
			NeedsClone: needsClone,
			ContainingTypes: new([.. ContainingTypeDeclarations(target)]),
			Implements: implements,
			Members: new([.. members]),
			Diagnostics: new([.. diagnostics]));
	}

	private static void Execute(SourceProductionContext context, UhtTypeToGenerate model)
	{
		foreach (DiagnosticInfo diagnostic in model.Diagnostics)
		{
			context.ReportDiagnostic(diagnostic.ToDiagnostic());
		}

		if (model.NeedsSource)
		{
			context.AddSource(model.HintName, SourceText.From(UhtSourceGeneratorEmitter.Emit(model), Encoding.UTF8));
		}
	}

	private static (bool noCache, bool noClone) CollectionAttributeSettings(AttributeData? attributeData)
	{
		bool noCache = false;
		bool noClone = false;

		if (attributeData != null)
		{
			foreach (KeyValuePair<string, TypedConstant> arg in attributeData.NamedArguments)
			{
				if (arg.Key == "NoCache")
				{
					if (arg.Value.Value != null && (bool)arg.Value.Value)
					{
						noCache = true;
					}
				}
				else if (arg.Key == "NoClone")
				{
					if (arg.Value.Value != null && (bool)arg.Value.Value)
					{
						noClone = true;
					}
				}
			}
		}
		return (noCache, noClone);
	}

	/// <summary>
	/// Locates important constructors and methods that might be defined in the type.
	/// </summary>
	private static UhtTypeImplements FindImplementations(INamedTypeSymbol target, UhtSourceType sourceType, Compilation compilation, UhtSourceContext uht, CancellationToken cancellationToken)
	{
		bool hasReadConstructor = false;
		bool hasCloneConstructor = false;
		bool hasWrite = false;
		bool hasClone = false;
		bool hasReadBeginHook = false;
		bool hasReadEndHook = false;
		bool hasWriteBeginHook = false;
		bool hasWriteEndHook = false;
		bool hasCloneBeginHook = false;
		bool hasCloneEndHook = false;

		foreach (SyntaxReference reference in target.DeclaringSyntaxReferences)
		{
			if (reference.GetSyntax(cancellationToken) is not TypeDeclarationSyntax declaration)
			{
				continue;
			}

			SemanticModel? semanticModel = null;
			foreach (MemberDeclarationSyntax member in declaration.Members)
			{
				cancellationToken.ThrowIfCancellationRequested();
				switch (member)
				{
					case ConstructorDeclarationSyntax candidate:
						semanticModel ??= compilation.GetSemanticModel(reference.SyntaxTree);
						if (sourceType == UhtSourceType.EngineClass)
						{
							hasReadConstructor = hasReadConstructor || IsConstructor(candidate, semanticModel, cancellationToken, [uht.Reader, uht.UhtType]);
							hasCloneConstructor = hasCloneConstructor || IsConstructor(candidate, semanticModel, cancellationToken, [target, uht.UhtType]);
						}
						else
						{
							hasReadConstructor = hasReadConstructor || IsConstructor(candidate, semanticModel, cancellationToken, [uht.Reader]);
							hasCloneConstructor = hasCloneConstructor || IsConstructor(candidate, semanticModel, cancellationToken, [target]);
						}
						break;

					case MethodDeclarationSyntax candidate:
						semanticModel ??= compilation.GetSemanticModel(reference.SyntaxTree);
						if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.WriteMethodName)
						{
							hasWrite = hasWrite || IsMethod(candidate, semanticModel, cancellationToken, [uht.Writer], null);
						}
						else if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.ReadBeginHookName)
						{
							hasReadBeginHook = hasReadBeginHook || IsMethod(candidate, semanticModel, cancellationToken, [uht.Reader], null);
						}
						else if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.ReadEndHookName)
						{
							hasReadEndHook = hasReadEndHook || IsMethod(candidate, semanticModel, cancellationToken, [uht.Reader], null);
						}
						else if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.WriteBeginHookName)
						{
							hasWriteBeginHook = hasWriteBeginHook || IsMethod(candidate, semanticModel, cancellationToken, [uht.Writer], null);
						}
						else if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.WriteEndHookName)
						{
							hasWriteEndHook = hasWriteEndHook || IsMethod(candidate, semanticModel, cancellationToken, [uht.Writer], null);
						}
						else if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.BeginCloneHookName)
						{
							hasCloneBeginHook = hasCloneBeginHook || IsMethod(candidate, semanticModel, cancellationToken, [target], null);
						}
						else if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.EndCloneHookName)
						{
							hasCloneEndHook = hasCloneEndHook || IsMethod(candidate, semanticModel, cancellationToken, [target], null);
						}
						else if (sourceType == UhtSourceType.EngineClass)
						{
							if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.CloneMethodName)
							{
								hasClone = hasClone || IsMethod(candidate, semanticModel, cancellationToken, [uht.UhtType], uht.UhtType);
							}
						}
						else if (sourceType == UhtSourceType.NonEngineType)
						{
							if (candidate.Identifier.ValueText == UhtSourceGeneratorMappings.CloneMethodName)
							{
								hasClone = hasClone || IsMethod(candidate, semanticModel, cancellationToken, [], target);
							}
						}
						break;
				}
			}
		}

		return new(
			HasReadConstructor: hasReadConstructor,
			HasCloneConstructor: hasCloneConstructor,
			HasWrite: hasWrite, 
			HasClone: hasClone,
			HasReadBeginHook: hasReadBeginHook, 
			HasReadEndHook: hasReadEndHook, 
			HasWriteBeginHook: hasWriteBeginHook, 
			HasWriteEndHook: hasWriteEndHook,
			HasCloneBeginHook: hasCloneBeginHook,
			HasCloneEndHook: hasCloneEndHook);
	}

	private static bool IsConstructor(ConstructorDeclarationSyntax syntax, SemanticModel semanticModel, CancellationToken cancellationToken, INamedTypeSymbol?[] parameters)
	{
		if (semanticModel.GetDeclaredSymbol(syntax, cancellationToken) is not IMethodSymbol symbol)
		{
			return false;
		}
		return CheckMethodParameters(symbol, parameters);
	}

	private static bool IsMethod(MethodDeclarationSyntax syntax, SemanticModel semanticModel, CancellationToken cancellationToken, INamedTypeSymbol?[] parameters, INamedTypeSymbol? returnType)
	{
		if (semanticModel.GetDeclaredSymbol(syntax, cancellationToken) is not IMethodSymbol symbol)
		{
			return false;
		}
		if (symbol.IsStatic)
		{
			return false;
		}
		if (returnType == null && !symbol.ReturnsVoid)
		{
			return false;
		}
		if (returnType != null && (symbol.ReturnsVoid || !symbol.ReturnType.IsOriginalDefinitionOfType(returnType)))
		{
			return false;
		}
		return CheckMethodParameters(symbol, parameters);
	}

	private static bool CheckMethodParameters(IMethodSymbol symbol, INamedTypeSymbol?[] parameters)
	{
		if (symbol.Parameters.Length != parameters.Length)
		{
			return false;
		}
		for (int index = 0; index < symbol.Parameters.Length; index++)
		{
			if (!symbol.Parameters[index].Type.IsOriginalDefinitionOfType(parameters[index]))
			{
				return false;
			}
		}
		return true;
	}

	/// <summary>
	/// The marked fields and properties, in declaration order. Ordering by source position (rather than
	/// symbol order) keeps the wire order stable for types split across several partial declarations.
	/// </summary>
	private static IEnumerable<ISymbol> GetMarkedMembers(INamedTypeSymbol target)
	{
		List<ISymbol> marked = [];
		foreach (ISymbol member in target.GetMembers())
		{
			if (member is IFieldSymbol { AssociatedSymbol: null } or IPropertySymbol
				&& !member.IsStatic
				&& member.HasAttribute(UhtSourceGeneratorMappings.ElementAttributeName))
			{
				marked.Add(member);
			}
		}

		marked.Sort(static (left, right) =>
		{
			Location leftLocation = left.Locations[0];
			Location rightLocation = right.Locations[0];
			int compare = StringComparer.Ordinal.Compare(
				leftLocation.SourceTree?.FilePath ?? "",
				rightLocation.SourceTree?.FilePath ?? "");
			return compare != 0 ? compare : leftLocation.SourceSpan.Start.CompareTo(rightLocation.SourceSpan.Start);
		});
		return marked;
	}

	/// <summary>
	/// Whether a constructor body can assign the member. Fields are assignable unless const, and a
	/// property needs either a setter or a backing field (a get-only auto-property is assignable from a
	/// constructor).
	/// </summary>
	private static bool IsAssignableFromConstructor(ISymbol member, INamedTypeSymbol target)
	{
		switch (member)
		{
			case IFieldSymbol field:
				return !field.IsConst;

			case IPropertySymbol property:
				if (property.SetMethod != null)
				{
					return true;
				}
				foreach (IFieldSymbol candidate in target.GetMembers().OfType<IFieldSymbol>())
				{
					if (SymbolEqualityComparer.Default.Equals(candidate.AssociatedSymbol, property))
					{
						return true;
					}
				}
				return false;

			default:
				return false;
		}
	}

	private static bool IsNullableArray(ITypeSymbol type) =>
		type is IArrayTypeSymbol && type.NullableAnnotation == NullableAnnotation.Annotated;

	/// <summary>
	/// The <c>partial</c> declarations of every containing type, outermost first, so the generated members
	/// can be nested back inside them.
	/// </summary>
	private static IEnumerable<string> ContainingTypeDeclarations(INamedTypeSymbol target)
	{
		List<string> declarations = [];
		for (INamedTypeSymbol? containing = target.ContainingType; containing != null; containing = containing.ContainingType)
		{
			declarations.Insert(0, $"partial {containing.TypeKeyword} {containing.Name}");
		}
		return declarations;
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
