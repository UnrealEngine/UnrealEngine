// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		builder.Append($" value={Value.Text}");
	}
}
