// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.SourceGenerators.Tests;

[TestClass]
public class GeneratorTests
{
	[TestMethod]
	public void DefaultNameAndNamespace()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo { public int Count { get; set; } }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Assert.IsNotNull(assembly.GetType("MyApp.ReadOnlyFoo"), "Wrapper should be ReadOnlyFoo in the source namespace.");
		Assert.IsNotNull(assembly.GetType("MyApp.IReadOnlyFoo"), "Interface should be IReadOnlyFoo in the source namespace.");
	}

	[TestMethod]
	public void OverriddenNamesAndNamespaces()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper(Name = ""RoBar"", Namespace = ""Other.Wrappers"", InterfaceName = ""IRoFoo"", InterfaceNamespace = ""Other.Interfaces"")]
public partial class Bar { public string Value { get; set; } = """"; }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Assert.IsNotNull(assembly.GetType("Other.Wrappers.RoBar"), "Wrapper name/namespace override should be honoured.");
		Assert.IsNotNull(assembly.GetType("Other.Interfaces.IRoFoo"), "Interface name/namespace override should be honoured.");
	}

	[TestMethod]
	public void WrapperIsPartialWithGetOnlyProperties()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo { public int Count { get; set; } public string Name { get; set; } = """"; }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type wrapper = assembly.GetType("MyApp.ReadOnlyFoo")!;
		Assert.IsTrue(GeneratedTextContains(result, "partial class ReadOnlyFoo"), "Wrapper should be partial.");

		foreach (string name in new[] { "Count", "Name" })
		{
			PropertyInfo property = wrapper.GetProperty(name)!;
			Assert.IsNotNull(property, $"Wrapper should expose {name}.");
			Assert.IsTrue(property.CanRead, $"{name} should be readable.");
			Assert.IsFalse(property.CanWrite, $"{name} should be get-only.");
		}
	}

	[TestMethod]
	public void WrapperAndSourceImplementInterface()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo { public int Count { get; set; } }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type iface = assembly.GetType("MyApp.IReadOnlyFoo")!;
		Type wrapper = assembly.GetType("MyApp.ReadOnlyFoo")!;
		Type source = assembly.GetType("MyApp.Foo")!;

		Assert.IsTrue(iface.IsAssignableFrom(wrapper), "Wrapper should implement the read-only interface.");
		Assert.IsTrue(iface.IsAssignableFrom(source), "Partial source class should implement the read-only interface.");
	}

	[TestMethod]
	public void HandWrittenPropertyIsNotRegenerated()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo { public int Value { get; set; } }
public partial class ReadOnlyFoo { public int Value => 42; }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors(); // A regenerated Value would be a duplicate-member compile error.
		Assembly assembly = result.EmitAndLoad();

		Type wrapper = assembly.GetType("MyApp.ReadOnlyFoo")!;
		object instance = Activator.CreateInstance(wrapper, Activator.CreateInstance(assembly.GetType("MyApp.Foo")!))!;
		Assert.AreEqual(42, wrapper.GetProperty("Value")!.GetValue(instance), "Hand-written override should win.");

		Type iface = assembly.GetType("MyApp.IReadOnlyFoo")!;
		Assert.IsNotNull(iface.GetProperty("Value"), "Interface should still include the manually implemented property.");
	}

	[TestMethod]
	public void IgnoredPropertyIsExcluded()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo
{
	public int Keep { get; set; }
	[ReadOnlyWrapperIgnore] public int Skip { get; set; }
}
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type wrapper = assembly.GetType("MyApp.ReadOnlyFoo")!;
		Assert.IsNotNull(wrapper.GetProperty("Keep"));
		Assert.IsNull(wrapper.GetProperty("Skip"), "[ReadOnlyWrapperIgnore] property should be excluded.");
		Assert.IsNull(assembly.GetType("MyApp.IReadOnlyFoo")!.GetProperty("Skip"));
	}

	[TestMethod]
	public void NestedWrappedPropertyReturnsReadOnlyType()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Child { public int X { get; set; } }
[ReadOnlyWrapper]
public partial class Parent { public Child Kid { get; set; } = new(); }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type parentType = assembly.GetType("MyApp.Parent")!;
		Type childType = assembly.GetType("MyApp.Child")!;
		Type wrapper = assembly.GetType("MyApp.ReadOnlyParent")!;

		// Type is the read-only wrapper of the child.
		Assert.AreEqual("ReadOnlyChild", wrapper.GetProperty("Kid")!.PropertyType.Name, "Nested wrapped property should be exposed as its read-only wrapper.");

		// Value wraps the same underlying child instance.
		object parent = Activator.CreateInstance(parentType)!;
		object kid = parentType.GetProperty("Kid")!.GetValue(parent)!;
		childType.GetProperty("X")!.SetValue(kid, 7);

		object readOnlyParent = Activator.CreateInstance(wrapper, parent)!;
		object readOnlyKid = wrapper.GetProperty("Kid")!.GetValue(readOnlyParent)!;
		Assert.AreEqual(7, readOnlyKid.GetType().GetProperty("X")!.GetValue(readOnlyKid), "Nested wrapper should expose the wrapped child's value.");

		// The nested wrapper is constructed once in the constructor, so each access returns the same instance.
		object readOnlyKidAgain = wrapper.GetProperty("Kid")!.GetValue(readOnlyParent)!;
		Assert.AreSame(readOnlyKid, readOnlyKidAgain, "Nested read-only wrapper should be constructed once, not re-allocated per access.");
	}

	[TestMethod]
	public void CollectionsAreNarrowedToReadOnlyInterfaces()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo
{
	public List<string> ListProp { get; set; } = new();
	public string[] ArrayProp { get; set; } = System.Array.Empty<string>();
	public HashSet<string> SetProp { get; set; } = new();
	public Dictionary<string, string> DictProp { get; set; } = new();
	public Dictionary<string, HashSet<string>> NestedDictProp { get; set; } = new();
}
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type source = assembly.GetType("MyApp.Foo")!;
		Type wrapper = assembly.GetType("MyApp.ReadOnlyFoo")!;

		// Types are narrowed to the read-only interfaces.
		Assert.AreEqual(typeof(IReadOnlyList<string>), wrapper.GetProperty("ListProp")!.PropertyType);
		Assert.AreEqual(typeof(IReadOnlyList<string>), wrapper.GetProperty("ArrayProp")!.PropertyType);
		Assert.AreEqual(typeof(IReadOnlySet<string>), wrapper.GetProperty("SetProp")!.PropertyType);
		Assert.AreEqual(typeof(IReadOnlyDictionary<string, string>), wrapper.GetProperty("DictProp")!.PropertyType);
		Assert.AreEqual(typeof(IReadOnlyDictionary<string, IEnumerable<string>>), wrapper.GetProperty("NestedDictProp")!.PropertyType);

		// Values surface the wrapped collection contents.
		object foo = Activator.CreateInstance(source)!;
		((List<string>)source.GetProperty("ListProp")!.GetValue(foo)!).AddRange(["a", "b"]);
		source.GetProperty("ArrayProp")!.SetValue(foo, new[] { "c" });
		((HashSet<string>)source.GetProperty("SetProp")!.GetValue(foo)!).Add("d");
		((Dictionary<string, string>)source.GetProperty("DictProp")!.GetValue(foo)!)["k"] = "v";
		((Dictionary<string, HashSet<string>>)source.GetProperty("NestedDictProp")!.GetValue(foo)!)["k"] = ["x", "y"];

		object readOnlyFoo = Activator.CreateInstance(wrapper, foo)!;
		CollectionAssert.AreEqual(new[] { "a", "b" }, ((IReadOnlyList<string>)wrapper.GetProperty("ListProp")!.GetValue(readOnlyFoo)!).ToList());
		CollectionAssert.AreEqual(new[] { "c" }, ((IReadOnlyList<string>)wrapper.GetProperty("ArrayProp")!.GetValue(readOnlyFoo)!).ToList());
		CollectionAssert.AreEqual(new[] { "d" }, ((IReadOnlySet<string>)wrapper.GetProperty("SetProp")!.GetValue(readOnlyFoo)!).ToList());
		Assert.AreEqual("v", ((IReadOnlyDictionary<string, string>)wrapper.GetProperty("DictProp")!.GetValue(readOnlyFoo)!)["k"]);
		IReadOnlyDictionary<string, IEnumerable<string>> nested = (IReadOnlyDictionary<string, IEnumerable<string>>)wrapper.GetProperty("NestedDictProp")!.GetValue(readOnlyFoo)!;
		CollectionAssert.AreEqual(new[] { "x", "y" }, nested["k"].ToList());
	}

	[TestMethod]
	public void NestedDictionaryPreservesKeyComparer()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo
{
	public Dictionary<string, HashSet<string>> Map { get; set; } = new(System.StringComparer.OrdinalIgnoreCase);
}
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type source = assembly.GetType("MyApp.Foo")!;
		Type wrapper = assembly.GetType("MyApp.ReadOnlyFoo")!;

		object foo = Activator.CreateInstance(source)!;
		((Dictionary<string, HashSet<string>>)source.GetProperty("Map")!.GetValue(foo)!)["Key"] = ["a"];

		object readOnlyFoo = Activator.CreateInstance(wrapper, foo)!;
		IReadOnlyDictionary<string, IEnumerable<string>> map = (IReadOnlyDictionary<string, IEnumerable<string>>)wrapper.GetProperty("Map")!.GetValue(readOnlyFoo)!;

		// The case-insensitive comparer from the source dictionary must carry over to the projected one.
		Assert.IsTrue(map.ContainsKey("KEY"), "Projected read-only dictionary should preserve the source key comparer.");
	}

	[TestMethod]
	public void ObsoleteAttributeIsPropagated()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo { [System.Obsolete(""gone in 5.7"")] public bool Legacy { get; set; } }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		PropertyInfo property = assembly.GetType("MyApp.ReadOnlyFoo")!.GetProperty("Legacy")!;
		ObsoleteAttribute? obsolete = property.GetCustomAttribute<ObsoleteAttribute>();
		Assert.IsNotNull(obsolete, "[Obsolete] should be propagated to the wrapper property.");
		Assert.AreEqual("gone in 5.7", obsolete.Message);
	}

	[TestMethod]
	public void NonPartialSourceDoesNotGetInterfaceImplementation()
	{
		// A non-partial source class cannot be extended, so only the wrapper + interface are produced.
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public class Foo { public int Count { get; set; } }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type iface = assembly.GetType("MyApp.IReadOnlyFoo")!;
		Type source = assembly.GetType("MyApp.Foo")!;
		Assert.IsTrue(iface.IsAssignableFrom(assembly.GetType("MyApp.ReadOnlyFoo")!));
		Assert.IsFalse(iface.IsAssignableFrom(source), "Non-partial source class should not be made to implement the interface.");
	}

	[TestMethod]
	public void ExplicitInterfaceImplementationForCollections()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo { public List<string> Items { get; set; } = new(); public int Count { get; set; } }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type source = assembly.GetType("MyApp.Foo")!;
		Type iface = assembly.GetType("MyApp.IReadOnlyFoo")!;

		object instance = Activator.CreateInstance(source)!;
		((List<string>)source.GetProperty("Items")!.GetValue(instance)!).Add("hello");

		// The collection member is satisfied through an explicit interface implementation (non-matching type).
		object asInterface = instance;
		IReadOnlyList<string> items = (IReadOnlyList<string>)iface.GetProperty("Items")!.GetValue(asInterface)!;
		CollectionAssert.AreEqual(new[] { "hello" }, items.ToList());

		// The scalar member is satisfied implicitly by the mutable property itself.
		InterfaceMapping mapping = source.GetInterfaceMap(iface);
		MethodInfo countGetter = iface.GetProperty("Count")!.GetGetMethod()!;
		int index = Array.IndexOf(mapping.InterfaceMethods, countGetter);
		Assert.IsFalse(mapping.TargetMethods[index].IsPrivate, "Scalar Count should be implemented implicitly (public), not explicitly.");
	}

	[TestMethod]
	public void HandWrittenWrapperOnlyMemberIsSurfacedAndImplemented()
	{
		// 'Doubled' exists only on the wrapper (computed; no counterpart on Foo, cf. TargetRules.WithAutomationTests).
		// It must appear on the interface and be implemented on the partial source class by delegating to a wrapper.
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo { public int Value { get; set; } }
public partial class ReadOnlyFoo { public int Doubled => Value * 2; }
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type iface = assembly.GetType("MyApp.IReadOnlyFoo")!;
		Assert.IsNotNull(iface.GetProperty("Doubled"), "Wrapper-only member should be surfaced on the interface.");

		Type source = assembly.GetType("MyApp.Foo")!;
		object foo = Activator.CreateInstance(source)!;
		source.GetProperty("Value")!.SetValue(foo, 21);
		Assert.AreEqual(42, iface.GetProperty("Doubled")!.GetValue(foo), "Source class should implement the wrapper-only member via delegation.");
	}

	[TestMethod]
	public void NullablePropertiesPreserveNullability()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo
{
	public int? MaybeCount { get; set; }
	public List<string>? MaybeItems { get; set; }
}
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		// Nullable value types are visible through reflection.
		Type wrapper = assembly.GetType("MyApp.ReadOnlyFoo")!;
		Assert.AreEqual(typeof(int?), wrapper.GetProperty("MaybeCount")!.PropertyType);

		// Nullable reference annotations are not, so assert the generated text preserved the '?'.
		Assert.IsTrue(GeneratedTextContains(result, "IReadOnlyList<string>? MaybeItems"), "Nullable collection annotation should be preserved.");
	}

	[TestMethod]
	public void DocCommentsAreCopiedWithCrefsResolved()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Foo
{
	/// <summary>The widget count, related to <see cref=""Foo""/>.</summary>
	public int Count { get; set; }
}
";
		GeneratorResult result = RoslynTestHarness.Run(Source);
		result.AssertNoErrors();

		// The summary is copied to the generated members (wrapper + interface).
		Assert.IsTrue(GeneratedTextContains(result, "The widget count, related to"), "Doc comment should be copied onto generated members.");

		// The cref is rewritten to its documentation-id form so it resolves without any usings.
		Assert.IsTrue(GeneratedTextContains(result, "cref=\"T:MyApp.Foo\""), "Crefs should be resolved to their fully-qualified documentation-id form.");
		Assert.IsFalse(GeneratedTextContains(result, "cref=\"Foo\""), "The unqualified cref should not survive.");
	}

	private static bool GeneratedTextContains(GeneratorResult result, string fragment) => result.GeneratedText.Contains(fragment, StringComparison.Ordinal);
}
