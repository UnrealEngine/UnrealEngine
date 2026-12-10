// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.SourceGenerators.Annotations;

/// <summary>
/// Marks a type whose UHT input cache serialization should be generated.
///
/// See <see cref="UhtEngineClassAttribute"/> for a description of the different types of code generation
/// this attribute enables.
/// </summary>
[AttributeUsage(AttributeTargets.Class | AttributeTargets.Struct, Inherited = false)]
public sealed class UhtNonEngineTypeAttribute : Attribute
{
	/// <summary>
	/// If true, don't auto generate input cache code
	/// </summary>
	public bool NoCache { get; set; } = false;

	/// <summary>
	/// If true, don't clone this type
	/// </summary>
	public bool NoClone { get; set; } = false;
}

/// <summary>
/// This attribute is placed on classes that represent Unreal Engine classes.
/// 
/// Input Cache Support:
/// 
/// Uht types that have this attribute will attempt to auto-generate a constructor that reads from the input cache and
/// a write method that populates the input cache.  A hand-written implementation can be provided for both methods.
/// 
/// protected UhtMyType(UhtInputCacheReader reader, UhtType outer) { ... }
/// public override void Write(UhtInputCacheWriter writer) { ... }
/// 
/// Any logic that is not a straight member read/write goes in one of four optional hook methods, which
/// the generator calls when the type declares them:
/// <list type="bullet">
/// <item><description><c>void OnCacheReadBegin(UhtInputCacheReader reader)</c> - before the member reads</description></item>
/// <item><description><c>void OnCacheReadEnd(UhtInputCacheReader reader)</c> - after the member reads</description></item>
/// <item><description><c>void OnCacheWriteBegin(UhtInputCacheWriter writer)</c> - before the member writes</description></item>
/// <item><description><c>void OnCacheWriteEnd(UhtInputCacheWriter writer)</c> - after the member writes</description></item>
/// </list>
/// 
/// Cloning:
///
/// Uht types that have this attribute will attempt to cloning method.
/// 
/// protected UhtMyType(UhtMyType source, UhtType outer) { ... }
/// public override UhtType Clone(UhtType outer) { ... }
/// 
/// Any logic that is not a straight member read/write goes in one of two optional hook methods, which
/// the generator calls when the type declares them:
/// <list type="bullet">
/// <item><description><c>void OnCloneBegin(UhtMyType source)</c> - called from the constructor before elements are copied.</description></item>
/// <item><description><c>void OnCloneEnd(UhtMyType source)</c> - called from the constructor after elements are copied.</description></item>
/// </list>
/// </summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class UhtEngineClassAttribute : Attribute
{

	/// <summary>
	/// The name of the engine class excluding any prefix. If null, this type won't be added to the known
	/// engine types (currently only used to see if a type is a property).
	/// </summary>
	public string? Name { get; set; } = null;

	/// <summary>
	/// Collection of engine class names excluding any prefix.  Used to add this class to the list of known
	/// engine types (currently only used to see if a type is a property).
	/// </summary>
	public string[] Names { get; set; } = [];

	/// <summary>
	/// If true, don't auto generate input cache code
	/// </summary>
	public bool NoCache { get; set; } = false;

	/// <summary>
	/// If true, don't clone this type
	/// </summary>
	public bool NoClone { get; set; } = false;
}

/// <summary>
/// Opts a field or property of a <see cref="UhtEngineClassAttribute"/> type into the generated UHT input
/// cache serialization.
///
/// Members are read and written in declaration order, and the same order is used on both sides, so the
/// two halves cannot drift apart. The member only has to be assignable from a constructor, so get-only
/// auto-properties and <c>readonly</c> fields are both fine.
///
/// Supported member types are the integral primitives, <c>bool</c>, <c>string</c>, enums (serialized at
/// the width of their underlying type), <c>UhtType</c> derived references, other
/// <see cref="UhtEngineClassAttribute"/> types, and <c>List&lt;T&gt;</c> / <c>T[]</c> /
/// <c>IReadOnlyList&lt;T&gt;</c> of any of those. A nullable member is written with its optional
/// encoding, so <c>null</c> round-trips.
/// </summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property, Inherited = false)]
public sealed class UhtElementAttribute : Attribute
{
}
