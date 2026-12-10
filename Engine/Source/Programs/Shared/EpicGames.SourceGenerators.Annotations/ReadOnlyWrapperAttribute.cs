// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.SourceGenerators.Annotations;

/// <summary>
/// Marks a class for which the <c>EpicGames.SourceGenerators</c> ReadOnly wrapper generator should
/// produce a read-only wrapper class and a matching read-only interface.
///
/// By default, a class <c>Foo</c> in namespace <c>N</c> generates:
/// <list type="bullet">
/// <item><description>a wrapper <c>partial class ReadOnlyFoo</c> in <c>N</c></description></item>
/// <item><description>an interface <c>partial interface IReadOnlyFoo</c> in <c>N</c></description></item>
/// <item><description>(when <c>Foo</c> is declared <c>partial</c>) a partial of <c>Foo</c> that
/// implements <c>IReadOnlyFoo</c></description></item>
/// </list>
///
/// The wrapper holds the wrapped instance and exposes get-only properties for every public instance
/// property of the wrapped class (collections are narrowed to their read-only interfaces). A property
/// can be excluded with <see cref="ReadOnlyWrapperIgnoreAttribute"/>, or overridden by declaring it by
/// hand on the wrapper's partial.
/// </summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class ReadOnlyWrapperAttribute : Attribute
{
	/// <summary>
	/// Overrides the generated wrapper class name. Defaults to <c>ReadOnly</c> prefixed onto the
	/// wrapped class name (e.g. <c>Foo</c> becomes <c>ReadOnlyFoo</c>).
	/// </summary>
	public string? Name { get; set; }

	/// <summary>
	/// Overrides the namespace of the generated wrapper class. Defaults to the namespace of the
	/// wrapped class.
	/// </summary>
	public string? Namespace { get; set; }

	/// <summary>
	/// Overrides the generated interface name. Defaults to <c>I</c> prefixed onto the wrapper name
	/// (e.g. wrapper <c>ReadOnlyFoo</c> produces interface <c>IReadOnlyFoo</c>).
	/// </summary>
	public string? InterfaceName { get; set; }

	/// <summary>
	/// Overrides the namespace of the generated interface. Defaults to the namespace of the generated
	/// wrapper class.
	/// </summary>
	public string? InterfaceNamespace { get; set; }
}
