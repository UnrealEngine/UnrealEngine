// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.IO;
using System.Linq;
using System.Reflection;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.SourceGenerators.Tests;

/// <summary>
/// Result of running the generator against in-memory sources.
/// </summary>
internal sealed class GeneratorResult(GeneratorDriverRunResult runResult, Compilation outputCompilation)
{
	/// <summary>
	/// All generated source files concatenated.
	/// </summary>
	public string GeneratedText => String.Join("\n\n", runResult.GeneratedTrees.Select(tree => tree.ToString()));

	public ImmutableArray<Diagnostic> DiagnosticsWithId(string id) => [.. runResult.Diagnostics.Where(d => d.Id == id)];

	/// <summary>
	/// Fails the test if the generated compilation has any errors, surfacing them in the message.
	/// </summary>
	public void AssertNoErrors()
	{
		List<Diagnostic> errors = [.. outputCompilation.GetDiagnostics().Where(d => d.Severity == DiagnosticSeverity.Error)];
		if (errors.Count == 0)
		{
			return;
		}

		string errorsString = String.Join("\n", errors.Select(e => e.ToString()));
		Assert.Fail($"Generated compilation has errors:\n{errorsString}\n\n--- Generated ---\n{GeneratedText}");
	}

	/// <summary>
	/// Emits the generated compilation to memory and loads it for reflection-based assertions.
	/// </summary>
	public Assembly EmitAndLoad()
	{
		using MemoryStream stream = new();
		EmitResult result = outputCompilation.Emit(stream);
		if (!result.Success)
		{
			IEnumerable<Diagnostic> errors = result.Diagnostics.Where(d => d.Severity == DiagnosticSeverity.Error);
			string errorsString = String.Join("\n", errors.Select(e => e.ToString()));
			Assert.Fail($"Emit failed:\n{errorsString}\n\n--- Generated ---\n{GeneratedText}");
		}
		return Assembly.Load(stream.ToArray());
	}
}
