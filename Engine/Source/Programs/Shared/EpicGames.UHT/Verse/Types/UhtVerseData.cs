// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse data definition (Name:type = value or var Name:type = value)
/// </summary>
/// <remarks>
/// Construct new data
/// </remarks>
/// <param name="outer">Containing type</param>
/// <param name="name">Name of the data</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseData(UhtVerseType outer, string name, int lineNumber) : UhtVerseType(outer, name, lineNumber)
{

	/// <summary>
	/// True if the data is mutable (var)
	/// </summary>
	public bool IsVar { get; set; } = false;

	/// <summary>
	/// True if the data was declared with "live"
	/// </summary>
	public bool IsLive { get; set; } = false;

	/// <summary>
	/// Specifiers attached to the var keyword (var&lt;private&gt;)
	/// </summary>
	public List<UhtVerseSpecifier> VarSpecifiers { get; } = [];

	/// <summary>
	/// Access level of the var setter (var&lt;private&gt;)
	/// </summary>
	public UhtVerseAccessLevel VarAccessLevel { get; set; } = UhtVerseAccessLevel.Default;

	/// <summary>
	/// Type of the data, if specified
	/// </summary>
	public UhtVerseExpression? Type { get; set; } = null;

	/// <summary>
	/// Initial value of the data, if specified
	/// </summary>
	public UhtVerseExpression? Value { get; set; } = null;

	/// <summary>
	/// The definition operator ("=" or ":=") used before the value
	/// </summary>
	public string? DefineOperator { get; set; } = null;

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => IsVar ? UhtVerseTypeKind.Var : UhtVerseTypeKind.Data;

	/// <inheritdoc/>
	protected override void ResolveSelf(UhtResolvePhase phase)
	{
		base.ResolveSelf(phase);
		switch (phase)
		{
			case UhtResolvePhase.Bases:
				ResolveOverride();
				break;

			case UhtResolvePhase.Properties:
				break;

			case UhtResolvePhase.Final:
				break;
		}
		return;
	}

	/// <summary>
	/// This mirrors LinkDataDefinitionOverride in the uLang compiler.  A data member of a class overrides the inherited
	/// data member with the same name.  Like the compiler, the qualifier is not used.  The compiler also requires the type
	/// to be a subtype of the overridden member's type, which is not tested.
	/// </summary>
	private void ResolveOverride()
	{
		if (Outer is not UhtVerseClass outerClass)
		{
			return;
		}

		List<UhtVerseData> datum = outerClass.FindInheritedMembers<UhtVerseData>(NameIndex);
		OverriddenDefinition = datum.Count == 1 ? datum[0] : null;
	}

	/// <inheritdoc/>
	protected override void AppendDetails(StringBuilder builder)
	{
		base.AppendDetails(builder);
		if (VarAccessLevel != UhtVerseAccessLevel.Default)
		{
			builder.Append(" varaccess=").Append(VarAccessLevel);
		}
		if (IsLive)
		{
			builder.Append(" live");
		}
		if (Type != null)
		{
			builder.Append(" type=").Append(Type.Value.Text);
		}
		if (Value != null)
		{
			string value = Value.Value.Text.ToString();
			int newLine = value.IndexOfAny(['\r', '\n']);
			builder.Append(" value=").Append(newLine < 0 ? value : value[..newLine] + "...");
		}
	}
}
