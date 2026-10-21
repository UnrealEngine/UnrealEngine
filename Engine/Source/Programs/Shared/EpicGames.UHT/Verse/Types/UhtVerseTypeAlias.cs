// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse type alias (name := type{...})
/// </summary>
/// <remarks>
/// Construct a new type alias
/// </remarks>
/// <param name="outer">Containing type</param>
/// <param name="name">Name of the alias</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseTypeAlias(UhtVerseType outer, string name, int lineNumber) : UhtVerseType(outer, name, lineNumber)
{

	/// <summary>
	/// Type expression being aliased
	/// </summary>
	public UhtVerseExpression Value { get; set; }

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => UhtVerseTypeKind.TypeAlias;

	/// <inheritdoc/>
	protected override void AppendDetails(System.Text.StringBuilder builder)
	{
		base.AppendDetails(builder);
		builder.Append(" value=").Append(Value.Text);
	}
}
