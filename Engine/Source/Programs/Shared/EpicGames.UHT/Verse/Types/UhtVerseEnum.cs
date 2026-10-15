// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse enumeration definition
/// </summary>
/// <remarks>
/// Construct a new enumeration
/// </remarks>
/// <param name="outer">Containing type</param>
/// <param name="name">Name of the enumeration</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseEnum(UhtVerseType outer, string name, int lineNumber) : UhtVerseType(outer, name, lineNumber)
{

	/// <summary>
	/// Specifiers on the enum macro (enum&lt;open&gt;)
	/// </summary>
	public List<UhtVerseSpecifier> MacroSpecifiers { get; } = [];

	/// <summary>
	/// True if the enumeration is open
	/// </summary>
	public bool IsOpen => TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Open);

	/// <summary>
	/// Enumerators
	/// </summary>
	public IEnumerable<UhtVerseEnumValue> Values
	{
		get
		{
			foreach (UhtVerseType child in Children)
			{
				if (child is UhtVerseEnumValue value)
				{
					yield return value;
				}
			}
		}
	}

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => UhtVerseTypeKind.Enum;
}
