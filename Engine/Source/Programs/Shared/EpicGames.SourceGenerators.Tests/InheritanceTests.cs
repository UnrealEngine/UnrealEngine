// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Reflection;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.SourceGenerators.Tests;

[TestClass]
public class InheritanceTests
{
	private const string BaseAndDerived = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public partial class Base { public int A { get; set; } }
[ReadOnlyWrapper]
public partial class Derived : Base { public int B { get; set; } }
";

	[TestMethod]
	public void DerivedWrapperExtendsBaseWrapper()
	{
		GeneratorResult result = RoslynTestHarness.Run(BaseAndDerived);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type baseWrapper = assembly.GetType("MyApp.ReadOnlyBase")!;
		Type derivedWrapper = assembly.GetType("MyApp.ReadOnlyDerived")!;
		Assert.AreEqual(baseWrapper, derivedWrapper.BaseType, "ReadOnlyDerived should extend ReadOnlyBase.");
	}

	[TestMethod]
	public void DerivedInterfaceExtendsBaseInterface()
	{
		GeneratorResult result = RoslynTestHarness.Run(BaseAndDerived);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type baseInterface = assembly.GetType("MyApp.IReadOnlyBase")!;
		Type derivedInterface = assembly.GetType("MyApp.IReadOnlyDerived")!;
		CollectionAssert.Contains(derivedInterface.GetInterfaces(), baseInterface, "IReadOnlyDerived should extend IReadOnlyBase.");
	}

	[TestMethod]
	public void DerivedWrapperOnlyDeclaresOwnProperties()
	{
		GeneratorResult result = RoslynTestHarness.Run(BaseAndDerived);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type derivedWrapper = assembly.GetType("MyApp.ReadOnlyDerived")!;

		PropertyInfo? ownB = derivedWrapper.GetProperty("B", BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly);
		PropertyInfo? declaredA = derivedWrapper.GetProperty("A", BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly);
		Assert.IsNotNull(ownB, "ReadOnlyDerived should declare B.");
		Assert.IsNull(declaredA, "ReadOnlyDerived should not re-declare the inherited A.");
		Assert.AreEqual("ReadOnlyBase", derivedWrapper.GetProperty("A")!.DeclaringType!.Name, "A should be inherited from ReadOnlyBase.");
	}

	[TestMethod]
	public void DerivedWrapperResolvesInheritedMembersAtRuntime()
	{
		GeneratorResult result = RoslynTestHarness.Run(BaseAndDerived);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type derived = assembly.GetType("MyApp.Derived")!;
		object instance = Activator.CreateInstance(derived)!;
		derived.GetProperty("A")!.SetValue(instance, 11);
		derived.GetProperty("B")!.SetValue(instance, 22);

		Type derivedWrapper = assembly.GetType("MyApp.ReadOnlyDerived")!;
		object wrapper = Activator.CreateInstance(derivedWrapper, instance)!;
		Assert.AreEqual(11, derivedWrapper.GetProperty("A")!.GetValue(wrapper));
		Assert.AreEqual(22, derivedWrapper.GetProperty("B")!.GetValue(wrapper));
	}

	// Base declares a virtual/abstract property; the derived source overrides it. The base wrapper already
	// wraps it, so the derived wrapper must NOT re-wrap it (doing so would hide the base member: CS0108).
	private const string VirtualOverride = @"
using EpicGames.SourceGenerators.Annotations;
namespace MyApp;
[ReadOnlyWrapper]
public abstract partial class Base { public abstract int Shared { get; set; } public int BaseOnly { get; set; } }
[ReadOnlyWrapper]
public partial class Derived : Base { public override int Shared { get; set; } public int DerivedOnly { get; set; } }
";

	[TestMethod]
	public void OverriddenPropertyIsNotReWrappedOnDerivedWrapper()
	{
		GeneratorResult result = RoslynTestHarness.Run(VirtualOverride);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type derivedWrapper = assembly.GetType("MyApp.ReadOnlyDerived")!;

		// The overridden property must be inherited from ReadOnlyBase, not re-declared on ReadOnlyDerived.
		Assert.IsNull(
			derivedWrapper.GetProperty("Shared", BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly),
			"Overridden property should not be re-wrapped on the derived wrapper (would hide the base member, CS0108).");
		Assert.AreEqual("ReadOnlyBase", derivedWrapper.GetProperty("Shared")!.DeclaringType!.Name);

		// A genuinely new property on the derived type is still declared on the derived wrapper.
		Assert.IsNotNull(
			derivedWrapper.GetProperty("DerivedOnly", BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly),
			"Newly-declared properties should still be wrapped on the derived wrapper.");
	}

	[TestMethod]
	public void OverriddenPropertyResolvesToOverrideValueAtRuntime()
	{
		GeneratorResult result = RoslynTestHarness.Run(VirtualOverride);
		result.AssertNoErrors();
		Assembly assembly = result.EmitAndLoad();

		Type derived = assembly.GetType("MyApp.Derived")!;
		object instance = Activator.CreateInstance(derived)!;
		derived.GetProperty("Shared")!.SetValue(instance, 99);

		Type derivedWrapper = assembly.GetType("MyApp.ReadOnlyDerived")!;
		object wrapper = Activator.CreateInstance(derivedWrapper, instance)!;

		// Read through the base wrapper's inherited accessor; virtual dispatch must return the override's value.
		Assert.AreEqual(99, derivedWrapper.GetProperty("Shared")!.GetValue(wrapper), "Overridden value must resolve via the base wrapper.");
	}
}
