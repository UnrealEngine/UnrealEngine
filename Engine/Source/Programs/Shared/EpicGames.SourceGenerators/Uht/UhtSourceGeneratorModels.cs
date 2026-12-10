// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.SourceGenerators.Diagnostics;

namespace EpicGames.SourceGenerators.Uht;

/// <summary>
/// Represents the attribute type used on this type
/// </summary>
internal enum UhtSourceType
{
	EngineClass,
	NonEngineType,
}

/// <summary>
/// Interface used to abstract the generation of type specific code
/// </summary>
internal interface IUhtTypeMapping
{
	void AppendInputCacheRead(StringBuilder builder, string elementName);
	void AppendInputCacheWrite(StringBuilder builder, string elementName);
}

/// <summary>
/// One member to serialize, reduced to the exact expressions to emit. Value-equatable so the pipeline
/// caches it.
/// </summary>
/// <param name="Name">Name of the field or property, used verbatim as the accessor.</param>
/// <param name="FullyQualifiedTypeName">Fully qualified type name</param>
/// <param name="IsProperty">True if the type is some form of a property</param>
/// <param name="IsOptional">True if the type is optional</param>
/// <param name="Mapping">Mapping object used to generate code for the type in question.</param>
internal sealed record UhtElement(
	string Name,
	string FullyQualifiedTypeName,
	bool IsProperty,
	bool IsOptional,
	IUhtTypeMapping Mapping);

/// <summary>
/// Collection of all the methods of interest that a type might already implement
/// </summary>
/// <param name="HasReadConstructor">Implements the cache read constructor with outer parameter</param>
/// <param name="HasCloneConstructor">Implementation the clone constructor with outer parameter</param>
/// <param name="HasWrite">Implements the cache write method</param>
/// <param name="HasClone">Implements the clone method</param>
/// <param name="HasReadBeginHook">Implements the cache OnCacheReadBegin method</param>
/// <param name="HasReadEndHook">Implements the cache OnCacheReadEnd method</param>
/// <param name="HasWriteBeginHook">Implements the cache OnCacheWriteBegin method</param>
/// <param name="HasWriteEndHook">Implements the cache OnCacheWriteEnd method</param>
/// <param name="HasCloneBeginHook">Implements the clone's OnCloneBegin method</param>
/// <param name="HasCloneEndHook">Implements the clone's OnCloneEnd method</param>
internal sealed record UhtTypeImplements(
	bool HasReadConstructor,
	bool HasCloneConstructor,
	bool HasWrite,
	bool HasClone,
	bool HasReadBeginHook,
	bool HasReadEndHook,
	bool HasWriteBeginHook,
	bool HasWriteEndHook,
	bool HasCloneBeginHook,
	bool HasCloneEndHook);

/// <summary>
/// The fully-resolved description of one type's information. Value-equatable so the pipeline caches it.
/// </summary>
internal sealed record UhtTypeToGenerate(
	string HintName,
	string Namespace,
	string TypeKeyword,
	string Name,
	UhtSourceType SourceType,
	bool IsAbstract,
	bool NoCache,
	bool NoClone,
	bool NeedsReadConstructor,
	bool NeedsCloneConstructor,
	bool NeedsWrite,
	bool NeedsClone,
	EquatableArray<string> ContainingTypes,
	UhtTypeImplements Implements,
	EquatableArray<UhtElement> Members,
	EquatableArray<DiagnosticInfo> Diagnostics)
{

	/// <summary>
	/// Returns true if a source file needs to be generated
	/// </summary>
	public bool NeedsSource => NeedsReadConstructor || NeedsWrite || NeedsCloneConstructor || NeedsClone;
}
