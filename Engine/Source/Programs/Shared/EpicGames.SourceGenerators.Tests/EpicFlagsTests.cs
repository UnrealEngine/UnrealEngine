// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.IO;
using System.Linq;
using System.Reflection;
using EpicGames.SourceGenerators.Annotations;
using EpicGames.SourceGenerators.Flags;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.SourceGenerators.Tests;

/// <summary>
/// Drives <see cref="EpicFlagsGenerator"/> over in-memory sources.
/// </summary>
internal static class EpicFlagsTestHarness
{
	public static GeneratorResult Run(params string[] sources)
	{
		CSharpParseOptions parseOptions = new(LanguageVersion.Latest);
		List<SyntaxTree> trees = [.. sources.Select(source => CSharpSyntaxTree.ParseText(source, parseOptions))];

		CSharpCompilation compilation = CSharpCompilation.Create(
			"EpicGames.SourceGenerators.EpicFlagsTestInput",
			trees,
			s_references,
			new(OutputKind.DynamicallyLinkedLibrary, nullableContextOptions: NullableContextOptions.Enable));

		GeneratorDriver driver = CSharpGeneratorDriver.Create(new EpicFlagsGenerator());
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

		// Ensure the markup assembly is available so [EpicFlags] resolves.
		string sharedPath = typeof(EpicFlagsAttribute).Assembly.Location;
		byName[Path.GetFileNameWithoutExtension(sharedPath)] = MetadataReference.CreateFromFile(sharedPath);

		return [.. byName.Values];
	}
}

/// <summary>
/// Tests for the [EpicFlags] extension generator.
/// </summary>
[TestClass]
public class EpicFlagsTests
{
	[TestMethod]
	public void GeneratedMethodsTestFlags()
	{
		const string Source = @"
using System;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;

[Flags]
[EpicFlags]
public enum MyFlags
{
	None = 0,
	A = 1 << 0,
	B = 1 << 1,
	C = 1 << 2,
}

public static class Probe
{
	public static bool Any(MyFlags flags, MyFlags test) => flags.HasAnyFlags(test);
	public static bool All(MyFlags flags, MyFlags test) => flags.HasAllFlags(test);
	public static bool Exact(MyFlags flags, MyFlags test, MyFlags match) => flags.HasExactFlags(test, match);
}
";
		GeneratorResult result = EpicFlagsTestHarness.Run(Source);
		result.AssertNoErrors();
		Assert.Contains("public static partial class MyFlagsExtensions", result.GeneratedText);
		Assert.Contains("extension(global::MyApp.MyFlags inFlags)", result.GeneratedText);

		Assembly assembly = result.EmitAndLoad();
		Type probe = assembly.GetType("MyApp.Probe")!;
		Type flags = assembly.GetType("MyApp.MyFlags")!;
		object a = Enum.ToObject(flags, 1);
		//object b = Enum.ToObject(flags, 2);
		object ab = Enum.ToObject(flags, 3);
		object c = Enum.ToObject(flags, 4);
		object none = Enum.ToObject(flags, 0);

		Assert.IsTrue(Invoke(probe, "Any", a, ab));
		Assert.IsFalse(Invoke(probe, "Any", c, ab));
		Assert.IsTrue(Invoke(probe, "All", ab, a));
		Assert.IsFalse(Invoke(probe, "All", a, ab));
		Assert.IsTrue(Invoke(probe, "Exact", a, ab, a));
		Assert.IsFalse(Invoke(probe, "Exact", ab, ab, a));
		Assert.IsTrue(Invoke(probe, "Exact", c, ab, none));
	}

	[TestMethod]
	public void HandWrittenPartialIsMerged()
	{
		const string Source = @"
using System;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;

[Flags, EpicFlags]
public enum MyFlags { None = 0, A = 1 }

public static partial class MyFlagsExtensions
{
	public static bool IsA(this MyFlags flags) => flags.HasAnyFlags(MyFlags.A);
}
";
		GeneratorResult result = EpicFlagsTestHarness.Run(Source);
		result.AssertNoErrors();
	}

	[TestMethod]
	public void InternalAndNestedEnumsGetInternalExtensions()
	{
		const string Source = @"
using System;
using EpicGames.SourceGenerators.Annotations;

[Flags, EpicFlags]
internal enum GlobalFlags { None = 0, A = 1 }

namespace MyApp
{
	public class Outer
	{
		[Flags, EpicFlags]
		internal enum NestedFlags { None = 0, A = 1 }

		internal static bool Probe(NestedFlags flags) => flags.HasAnyFlags(NestedFlags.A);
	}
}
";
		GeneratorResult result = EpicFlagsTestHarness.Run(Source);
		result.AssertNoErrors();
		Assert.Contains("internal static partial class GlobalFlagsExtensions", result.GeneratedText);
		Assert.Contains("internal static partial class NestedFlagsExtensions", result.GeneratedText);
		Assert.Contains("extension(global::MyApp.Outer.NestedFlags inFlags)", result.GeneratedText);
	}

	[TestMethod]
	public void PrivateNestedEnumIsReported()
	{
		const string Source = @"
using System;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;

public class Outer
{
	[Flags, EpicFlags]
	private enum Hidden { None = 0, A = 1 }
}
";
		GeneratorResult result = EpicFlagsTestHarness.Run(Source);
		Assert.HasCount(1, result.DiagnosticsWithId("EPFL001"));
		Assert.AreEqual("", result.GeneratedText);
	}

	[TestMethod]
	public void GenericContainerIsReported()
	{
		const string Source = @"
using System;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;

public class Outer<T>
{
	[Flags, EpicFlags]
	public enum Nested { None = 0, A = 1 }
}
";
		GeneratorResult result = EpicFlagsTestHarness.Run(Source);
		Assert.HasCount(1, result.DiagnosticsWithId("EPFL001"));
	}

	[TestMethod]
	public void MissingFlagsAttributeWarns()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;

[EpicFlags]
public enum NotFlags { None = 0, A = 1 }
";
		GeneratorResult result = EpicFlagsTestHarness.Run(Source);
		result.AssertNoErrors();
		Assert.HasCount(1, result.DiagnosticsWithId("EPFL002"));
		Assert.Contains("public static partial class NotFlagsExtensions", result.GeneratedText);
	}

	private static bool Invoke(Type type, string name, params object[] args) =>
		(bool)type.GetMethod(name, BindingFlags.Public | BindingFlags.Static)!.Invoke(null, args)!;
}
