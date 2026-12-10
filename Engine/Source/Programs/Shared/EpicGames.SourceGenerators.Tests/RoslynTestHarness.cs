// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.IO;
using System.Linq;
using EpicGames.SourceGenerators.Annotations;
using EpicGames.SourceGenerators.ReadOnly;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;

namespace EpicGames.SourceGenerators.Tests;

/// <summary>
/// Drives <see cref="ReadOnlyWrapperGenerator"/> over in-memory source strings, exposing the generated
/// sources, diagnostics, and (optionally) the emitted assembly for reflection-based assertions.
/// </summary>
internal static class RoslynTestHarness
{
	public static GeneratorResult Run(params string[] sources)
	{
		CSharpParseOptions parseOptions = new(LanguageVersion.Latest);
		List<SyntaxTree> trees = [.. sources.Select(source => CSharpSyntaxTree.ParseText(source, parseOptions))];

		CSharpCompilation compilation = CSharpCompilation.Create(
			"EpicGames.SourceGenerators.TestInput",
			trees,
			s_references,
			new(OutputKind.DynamicallyLinkedLibrary, nullableContextOptions: NullableContextOptions.Enable));

		GeneratorDriver driver = CSharpGeneratorDriver.Create(new ReadOnlyWrapperGenerator());
		driver = driver.RunGeneratorsAndUpdateCompilation(compilation, out Compilation outputCompilation, out _);

		return new(driver.GetRunResult(), outputCompilation);
	}

	private static readonly ImmutableArray<MetadataReference> s_references = BuildReferences();

	private static ImmutableArray<MetadataReference> BuildReferences()
	{
		Dictionary<string, MetadataReference> byName = new(StringComparer.OrdinalIgnoreCase);

		string trustedAssemblies = (string)(AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") ?? "");
		foreach (string path in trustedAssemblies.Split(Path.PathSeparator))
		{
			if (!String.IsNullOrEmpty(path) && File.Exists(path))
			{
				byName[Path.GetFileNameWithoutExtension(path)] = MetadataReference.CreateFromFile(path);
			}
		}

		// Ensure the markup assembly is available so [ReadOnlyWrapper] resolves.
		string sharedPath = typeof(ReadOnlyWrapperAttribute).Assembly.Location;
		byName[Path.GetFileNameWithoutExtension(sharedPath)] = MetadataReference.CreateFromFile(sharedPath);

		return [.. byName.Values];
	}
}
