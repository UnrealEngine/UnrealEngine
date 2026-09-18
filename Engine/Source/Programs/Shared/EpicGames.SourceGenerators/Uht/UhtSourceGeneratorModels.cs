// Copyright Epic Games, Inc. All Rights Reserved.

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
/// <param name="Mapping">Mapping object used to generate code for the type in question.</param>
internal sealed record UhtElement(string Name, IUhtTypeMapping Mapping);

/// <summary>
/// Collection of all the methods of interest that a type might already implement
/// </summary>
/// <param name="HasReadConstructorWithOuter">Implements the cache read constructor with outer parameter</param>
/// <param name="HasReadConstructorWithoutOuter">Implements the cache read constructor without outer parameter</param>
/// <param name="HasWrite">Implements the cache write method</param>
/// <param name="HasReadBeginHook">Implements the cache OnCacheReadBegin method</param>
/// <param name="HasReadEndHook">Implements the cache OnCacheReadEnd method</param>
/// <param name="HasWriteBeginHook">Implements the cache OnCacheWriteBegin method</param>
/// <param name="HasWriteEndHook">Implements the cache OnCacheWriteEnd method</param>
internal sealed record UhtTypeImplements(
	bool HasReadConstructorWithOuter,
	bool HasReadConstructorWithoutOuter,
	bool HasWrite,
	bool HasReadBeginHook,
	bool HasReadEndHook,
	bool HasWriteBeginHook,
	bool HasWriteEndHook);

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
	bool NeedsReadConstructor,
	bool NeedsWrite,
	EquatableArray<string> ContainingTypes,
	UhtTypeImplements Implements,
	EquatableArray<UhtElement> Members,
	EquatableArray<DiagnosticInfo> Diagnostics);
