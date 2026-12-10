// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections;
using System.Reflection;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.SourceGenerators.Tests;

/// <summary>
/// Tests for the UHT input cache generator. Most of these round-trip a real instance through the
/// generated Write method and back through the generated cache constructor, which is the property that
/// actually matters: the two halves must agree on order and on width.
/// </summary>
[TestClass]
public class UhtInputCacheTests
{
	[TestMethod]
	public void PrimitivesRoundTrip()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public bool Flag { get; set; }
	[UhtElement] public sbyte Tiny { get; set; }
	[UhtElement] public short Small { get; set; }
	[UhtElement] public int Count { get; set; }
	[UhtElement] public long Big { get; set; }
	[UhtElement] public byte Octet { get; set; }
	[UhtElement] public ushort USmall { get; set; }
	[UhtElement] public uint UCount { get; set; }
	[UhtElement] public ulong UBig { get; set; }
	[UhtElement] public string Name { get; set; } = """";

	public Widget() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type widget = assembly.GetType("MyApp.Widget")!;
		object original = Activator.CreateInstance(widget)!;
		Set(widget, original, "Flag", true);
		Set(widget, original, "Tiny", (sbyte)-3);
		Set(widget, original, "Small", (short)-300);
		Set(widget, original, "Count", 123456);
		Set(widget, original, "Big", -9_000_000_000L);
		Set(widget, original, "Octet", (byte)250);
		Set(widget, original, "USmall", (ushort)65000);
		Set(widget, original, "UCount", 4_000_000_000u);
		Set(widget, original, "UBig", 18_000_000_000_000_000_000uL);
		Set(widget, original, "Name", "hello");

		object copy = RoundTrip(assembly, widget, original);

		foreach (string name in new[] { "Flag", "Tiny", "Small", "Count", "Big", "Octet", "USmall", "UCount", "UBig", "Name" })
		{
			Assert.AreEqual(Get(widget, original, name), Get(widget, copy, name), $"{name} should survive the round trip.");
		}
	}

	[TestMethod]
	public void EnumsUseTheirUnderlyingWidth()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

public enum Narrow : byte { A, B }
public enum Wide : ulong { A, B }
public enum Plain { A, B }

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public Narrow N { get; set; }
	[UhtElement] public Wide W { get; set; }
	[UhtElement] public Plain P { get; set; }

	public Widget() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();

		string generated = result.GeneratedText;
		StringAssert.Contains(generated, "writer.WriteUInt8((byte)N)", "A byte-backed enum should serialize as UInt8.");
		StringAssert.Contains(generated, "writer.WriteUInt64((ulong)W)", "A ulong-backed enum should serialize as UInt64.");
		StringAssert.Contains(generated, "writer.WriteInt32((int)P)", "An enum with no explicit base should serialize as Int32.");
		StringAssert.Contains(generated, "N = (global::MyApp.Narrow)reader.ReadUInt8()", "The read side should match the write width.");

		Assembly assembly = result.EmitAndLoad();
		Type widget = assembly.GetType("MyApp.Widget")!;
		object original = Activator.CreateInstance(widget)!;
		Set(widget, original, "N", Enum.Parse(assembly.GetType("MyApp.Narrow")!, "B"));
		Set(widget, original, "W", Enum.Parse(assembly.GetType("MyApp.Wide")!, "B"));
		Set(widget, original, "P", Enum.Parse(assembly.GetType("MyApp.Plain")!, "B"));

		object copy = RoundTrip(assembly, widget, original);
		foreach (string name in new[] { "N", "W", "P" })
		{
			Assert.AreEqual(Get(widget, original, name), Get(widget, copy, name), $"{name} should survive the round trip.");
		}
	}

	[TestMethod]
	public void NullableStringRoundTripsNull()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public string? Maybe { get; set; }
	[UhtElement] public string Always { get; set; } = """";

	public Widget() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();
		StringAssert.Contains(result.GeneratedText, "WriteOptionalString(Maybe)", "A nullable string should use the optional encoding.");

		Assembly assembly = result.EmitAndLoad();
		Type widget = assembly.GetType("MyApp.Widget")!;
		object original = Activator.CreateInstance(widget)!;
		Set(widget, original, "Always", "here");

		object copy = RoundTrip(assembly, widget, original);
		Assert.IsNull(Get(widget, copy, "Maybe"), "A null string should come back as null, not empty.");
		Assert.AreEqual("here", Get(widget, copy, "Always"));
	}

	[TestMethod]
	public void ListsAndNestedCachedTypesRoundTrip()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial struct Pair
{
	[UhtElement] public string Key { get; set; }
	[UhtElement] public int Value { get; set; }

	public Pair(string key, int value) { Key = key; Value = value; }
}

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public List<string> Names { get; set; } = new();
	[UhtElement] public List<int>? MaybeNumbers { get; set; }
	[UhtElement] public List<Pair> Pairs { get; set; } = new();
	[UhtElement] public string[] Tags { get; set; } = System.Array.Empty<string>();
	[UhtElement] public List<List<int>> Nested { get; set; } = new();

	public Widget() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type pair = assembly.GetType("MyApp.Pair")!;
		Type widget = assembly.GetType("MyApp.Widget")!;
		object original = Activator.CreateInstance(widget)!;

		IList names = (IList)Get(widget, original, "Names")!;
		names.Add("alpha");
		names.Add("beta");

		IList pairs = (IList)Get(widget, original, "Pairs")!;
		pairs.Add(Activator.CreateInstance(pair, "k1", 1)!);
		pairs.Add(Activator.CreateInstance(pair, "k2", 2)!);

		Set(widget, original, "Tags", new[] { "t1", "t2", "t3" });

		IList nested = (IList)Get(widget, original, "Nested")!;
		nested.Add(new System.Collections.Generic.List<int> { 1, 2 });

		object copy = RoundTrip(assembly, widget, original);

		CollectionAssert.AreEqual((ICollection)names, (ICollection)Get(widget, copy, "Names")!);
		Assert.IsNull(Get(widget, copy, "MaybeNumbers"), "A null list should round-trip as null.");
		CollectionAssert.AreEqual(new[] { "t1", "t2", "t3" }, (ICollection)Get(widget, copy, "Tags")!);

		IList copiedPairs = (IList)Get(widget, copy, "Pairs")!;
		Assert.AreEqual(2, copiedPairs.Count);
		Assert.AreEqual("k2", pair.GetProperty("Key")!.GetValue(copiedPairs[1]));
		Assert.AreEqual(2, pair.GetProperty("Value")!.GetValue(copiedPairs[1]));

		IList copiedNested = (IList)Get(widget, copy, "Nested")!;
		CollectionAssert.AreEqual(new[] { 1, 2 }, (ICollection)copiedNested[0]!);
	}

	[TestMethod]
	public void OptionalNestedObjectRoundTripsNull()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Info
{
	[UhtElement] public int Value { get; set; }

	public Info() { }
}

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public Info? Detail { get; set; }

	public Widget() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();
		StringAssert.Contains(result.GeneratedText, "WriteOptionalObject(Detail", "A nullable cached reference should use the optional object encoding.");

		Assembly assembly = result.EmitAndLoad();
		Type widget = assembly.GetType("MyApp.Widget")!;
		Type info = assembly.GetType("MyApp.Info")!;

		object empty = Activator.CreateInstance(widget)!;
		Assert.IsNull(Get(widget, RoundTrip(assembly, widget, empty), "Detail"), "A null nested object should round-trip as null.");

		object populated = Activator.CreateInstance(widget)!;
		object detail = Activator.CreateInstance(info)!;
		Set(info, detail, "Value", 7);
		Set(widget, populated, "Detail", detail);

		object copy = RoundTrip(assembly, widget, populated);
		Assert.AreEqual(7, info.GetProperty("Value")!.GetValue(Get(widget, copy, "Detail")));
	}

	[TestMethod]
	public void UhtTypeMembersUseTheTypeTable()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
namespace MyApp;

public class Thing : UhtType { }

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public Thing Required { get; set; } = new();
	[UhtElement] public Thing? Optional { get; set; }
	[UhtElement] public UhtNamespace Space { get; set; } = new();

	public Widget() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();

		string generated = result.GeneratedText;
		StringAssert.Contains(generated, "writer.WriteType(Required)", "A UhtType reference should go through WriteType.");
		StringAssert.Contains(generated, "Required = (reader.ReadType() as global::MyApp.Thing)!", "A non-nullable UhtType reference should be null-forgiving.");
		StringAssert.Contains(generated, "Optional = reader.ReadType() as global::MyApp.Thing", "A nullable UhtType reference should stay nullable.");
		StringAssert.Contains(generated, "writer.WriteNamespace(Space)", "UhtNamespace should use the dedicated namespace API.");
		StringAssert.Contains(generated, "Space = reader.ReadNamespace()", "UhtNamespace should read back through the dedicated API.");
	}

	[TestMethod]
	public void DerivedTypeForwardsToBaseConstructorAndWrite()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtEngineClass]
public partial class Base : UhtType
{
	[UhtElement] public int BaseValue { get; set; }

	public Base() { }
}

[UhtEngineClass]
public partial class Derived : Base
{
	[UhtElement] public string DerivedValue { get; set; } = """";

	public Derived() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();

		string generated = result.GeneratedText;
		StringAssert.Contains(generated, "public Base(", "The base declaration's accessibility should be public?");
		StringAssert.Contains(generated, ": base(reader, outer)", "A derived type should forward to the base cache constructor.");
		StringAssert.Contains(generated, "base.Write(writer)", "An overriding Write should call the base first.");
		StringAssert.Contains(generated, "public override void Write", "The base Write should be override.");
	}

	[TestMethod]
	public void HooksAreCalledAroundTheGeneratedBodies()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public int Count { get; set; }

	public int ReadBeginCalls { get; set; }
	public int ReadEndCalls { get; set; }

	public Widget() { }

	private void OnCacheReadBegin(UhtInputCacheReader reader) => ReadBeginCalls++;
	private void OnCacheReadEnd(UhtInputCacheReader reader) => ReadEndCalls++;
	private void OnCacheWriteEnd(UhtInputCacheWriter writer) { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();

		string generated = result.GeneratedText;
		StringAssert.Contains(generated, "OnCacheReadBegin(reader);", "A declared read-begin hook should be called.");
		StringAssert.Contains(generated, "OnCacheReadEnd(reader);", "A declared read-end hook should be called.");
		StringAssert.Contains(generated, "OnCacheWriteEnd(writer);", "A declared write-end hook should be called.");
		Assert.IsFalse(generated.Contains("OnCacheWriteBegin", StringComparison.Ordinal), "An undeclared hook should not be called.");

		Assembly assembly = result.EmitAndLoad();
		Type widget = assembly.GetType("MyApp.Widget")!;
		object copy = RoundTrip(assembly, widget, Activator.CreateInstance(widget)!);
		Assert.AreEqual(1, Get(widget, copy, "ReadBeginCalls"));
		Assert.AreEqual(1, Get(widget, copy, "ReadEndCalls"));
	}

	[TestMethod]
	public void GetOnlyAutoPropertiesAndReadOnlyFieldsAreAssignable()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public int GetOnly { get; }
	[UhtElement] private readonly string _hidden;
	[UhtElement] public string Visible { get; init; }

	public Widget(int getOnly, string hidden) { GetOnly = getOnly; _hidden = hidden; Visible = hidden; }

	public string Hidden => _hidden;
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type widget = assembly.GetType("MyApp.Widget")!;
		object original = Activator.CreateInstance(widget, 11, "secret")!;
		object copy = RoundTrip(assembly, widget, original);

		Assert.AreEqual(11, Get(widget, copy, "GetOnly"), "A get-only auto-property should be assigned by the generated constructor.");
		Assert.AreEqual("secret", Get(widget, copy, "Hidden"), "A private readonly field should be assigned by the generated constructor.");
	}

	[TestMethod]
	public void MembersAreSerializedInDeclarationOrder()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public int First { get; set; }
	public int Skipped { get; set; }
	[UhtElement] public string Second { get; set; } = """";
	[UhtElement] public bool Third { get; set; }

	public Widget() { }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();

		string generated = result.GeneratedText;
		Assert.IsFalse(generated.Contains("Skipped", StringComparison.Ordinal), "An unmarked member should not be serialized.");

		int first = generated.IndexOf("WriteInt32(First)", StringComparison.Ordinal);
		int second = generated.IndexOf("WriteString(Second)", StringComparison.Ordinal);
		int third = generated.IndexOf("WriteBoolean(Third)", StringComparison.Ordinal);
		Assert.IsTrue(first < second && second < third, "Writes should follow declaration order.");

		int readFirst = generated.IndexOf("First = reader.ReadInt32()", StringComparison.Ordinal);
		int readSecond = generated.IndexOf("Second = reader.ReadString()", StringComparison.Ordinal);
		int readThird = generated.IndexOf("Third = reader.ReadBoolean()", StringComparison.Ordinal);
		Assert.IsTrue(readFirst < readSecond && readSecond < readThird, "Reads should follow the same order as writes.");
	}

	[TestMethod]
	public void UnsupportedMemberTypeIsReported()
	{
		const string Source = @"
using System.Collections.Generic;
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public Dictionary<string, int> Lookup { get; set; } = new();
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		Assert.AreEqual(1, result.DiagnosticsWithId("UHTC001").Length, "An unmappable member type should report UHTC001.");
	}

	[TestMethod]
	public void UnassignableMemberIsReported()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public int Computed => 42;
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		Assert.AreEqual(1, result.DiagnosticsWithId("UHTC002").Length, "A computed property should report UHTC002.");
	}

	[TestMethod]
	public void MarkedMemberOnUnmarkedTypeIsReported()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;

public partial class Widget
{
	[UhtElement] public int Count { get; set; }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		Assert.AreEqual(1, result.DiagnosticsWithId("UHTC003").Length, "A marked member on an unmarked type should report UHTC003.");
	}

	[TestMethod]
	public void NullableArrayIsReported()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

[UhtNonEngineType]
public partial class Widget
{
	[UhtElement] public int[]? Maybe { get; set; }
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		Assert.AreEqual(1, result.DiagnosticsWithId("UHTC004").Length, "A nullable array should report UHTC004 rather than silently losing null.");
	}

	[TestMethod]
	public void NestedTypesAreSupported()
	{
		const string Source = @"
using EpicGames.SourceGenerators.Annotations;
using EpicGames.UHT.Utils;
namespace MyApp;

public partial class Outer
{
	[UhtNonEngineType]
	public partial struct Inner
	{
		[UhtElement] public int Value { get; set; }

		public Inner(int value) { Value = value; }
	}
}
";
		GeneratorResult result = UhtInputCacheTestHarness.Run(Source);
		result.AssertNoErrors();
		StringAssert.Contains(result.GeneratedText, "partial class Outer", "A nested type should be re-nested inside its containing type.");

		Assembly assembly = result.EmitAndLoad();
		Type inner = assembly.GetType("MyApp.Outer+Inner")!;
		object original = Activator.CreateInstance(inner, 5)!;
		Assert.AreEqual(5, Get(inner, RoundTrip(assembly, inner, original), "Value"));
	}

	/// <summary>
	/// Writes <paramref name="original"/> through the generated Write method and reads it back through the
	/// generated cache constructor, returning the reconstructed instance.
	/// </summary>
	private static object RoundTrip(Assembly assembly, Type target, object original)
	{
		Type bufferType = assembly.GetType("EpicGames.UHT.Utils.UhtCacheBuffer")!;
		Type writerType = assembly.GetType("EpicGames.UHT.Utils.UhtInputCacheWriter")!;
		Type readerType = assembly.GetType("EpicGames.UHT.Utils.UhtInputCacheReader")!;

		object buffer = Activator.CreateInstance(bufferType)!;
		object writer = Activator.CreateInstance(writerType, buffer)!;
		target.GetMethod("Write", [writerType])!.Invoke(original, [writer]);

		object reader = Activator.CreateInstance(readerType, buffer)!;
		return Activator.CreateInstance(target, [reader])!;
	}

	private static void Set(Type type, object instance, string name, object? value) =>
		type.GetProperty(name)!.SetValue(instance, value);

	private static object? Get(Type type, object instance, string name) =>
		type.GetProperty(name, BindingFlags.Public | BindingFlags.Instance)!.GetValue(instance);
}
