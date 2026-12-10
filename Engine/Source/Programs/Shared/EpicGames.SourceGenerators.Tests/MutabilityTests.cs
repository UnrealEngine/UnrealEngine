// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Microsoft.CodeAnalysis;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.SourceGenerators.Tests;

[TestClass]
public class MutabilityTests
{
	private const string DiagnosticId = "EPICROW001";

	[TestMethod]
	public void MutableClassPropertyRaisesWarning()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
public class Mutable { public int X { get; set; } }
[ReadOnlyWrapper]
public partial class Foo { public Mutable MyMutableProperty { get; set; } = new(); }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		IReadOnlyList<Diagnostic> diagnostics = result.DiagnosticsWithId(DiagnosticId);
		Assert.HasCount(1, diagnostics, "A mutable class property should raise EPICROW001.");
		Assert.Contains("MyMutableProperty", diagnostics[0].GetMessage(), StringComparison.Ordinal);
	}

	[TestMethod]
	public void MutableStructFieldRaisesWarning()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
public struct Vec { public int X; }
[ReadOnlyWrapper]
public partial class Foo { public Vec MyMutableStruct { get; set; } }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		IReadOnlyList<Diagnostic> diagnostics = result.DiagnosticsWithId(DiagnosticId);
		Assert.HasCount(1, diagnostics, "A struct with a public mutable field should raise EPICROW001.");
		Assert.Contains("MyMutableStruct", diagnostics[0].GetMessage(), StringComparison.Ordinal);
	}

	[TestMethod]
	public void SafeTypesDoNotRaiseWarning()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
public readonly struct ReadOnlyVec { public int X { get; } public ReadOnlyVec(int x) { X = x; } }
public sealed class Immutable { public int X { get; } public Immutable(int x) { X = x; } }
[ReadOnlyWrapper]
public partial class Child { public int X { get; set; } }
[ReadOnlyWrapper]
public partial class Foo
{
	public int Primitive { get; set; }
	public string Text { get; set; } = """";
	public System.DateTime When { get; set; }
	public ReadOnlyVec Vec { get; set; }
	public Immutable Imm { get; set; } = new(0);
	public Child Wrapped { get; set; } = new();
}
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assert.IsEmpty(result.DiagnosticsWithId(DiagnosticId), "Provably read-only types should not raise EPICROW001.");
	}

	[TestMethod]
	public void MutableCollectionElementRaisesWarningButSafeElementDoesNot()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
public class MutPoco { public int X { get; set; } }
[ReadOnlyWrapper]
public partial class Foo
{
	public List<string> Safe { get; set; } = new();
	public List<MutPoco> Unsafe { get; set; } = new();
}
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		IReadOnlyList<Diagnostic> diagnostics = result.DiagnosticsWithId(DiagnosticId);
		Assert.HasCount(1, diagnostics, "Only the collection with a mutable element type should warn.");
		Assert.Contains("Unsafe", diagnostics[0].GetMessage());
	}

	[TestMethod]
	public void WarningCanBeSuppressedByIgnoreAttribute()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
public class Mutable { public int X { get; set; } }
[ReadOnlyWrapper]
public partial class Foo { [ReadOnlyWrapperIgnore] public Mutable M { get; set; } = new(); }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		Assert.IsEmpty(result.DiagnosticsWithId(DiagnosticId), "Ignored properties should not be analysed for interior mutability.");
	}
}
