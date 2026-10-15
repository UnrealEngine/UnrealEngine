// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Text;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse function definition or declaration
/// </summary>
/// <remarks>
/// Construct a new function
/// </remarks>
/// <param name="outer">Containing type</param>
/// <param name="name">Name of the function</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseFunction(UhtVerseType outer, string name, int lineNumber) : UhtVerseType(outer, name, lineNumber)
{

	/// <summary>
	/// Parameters of the function
	/// </summary>
	public List<UhtVerseParameter> Parameters { get; } = [];

	/// <summary>
	/// For extension methods ((Self:type).Name()), the receiver parameter
	/// </summary>
	public UhtVerseParameter? Receiver { get; set; } = null;

	/// <summary>
	/// Effect specifiers following the parameter list
	/// </summary>
	public List<UhtVerseSpecifier> EffectSpecifiers { get; } = [];

	/// <summary>
	/// Effects set by the effect specifiers
	/// </summary>
	public UhtVerseEffects Effects { get; set; } = UhtVerseEffects.None;

	/// <summary>
	/// Return type, if specified
	/// </summary>
	public UhtVerseExpression? ReturnType { get; set; } = null;

	/// <summary>
	/// Body of the function.  Null for declarations without a body.
	/// </summary>
	public UhtVerseExpression? Body { get; set; } = null;

	/// <summary>
	/// The definition operator ("=" or ":=") used before the body
	/// </summary>
	public string? DefineOperator { get; set; } = null;

	/// <summary>
	/// True if the function is an operator overload (operator'+')
	/// </summary>
	public bool IsOperator => Name.StartsWith("operator'", System.StringComparison.Ordinal) || Name.StartsWith("prefix'", System.StringComparison.Ordinal);

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => UhtVerseTypeKind.Function;

	/// <inheritdoc/>
	protected override void AppendDetails(StringBuilder builder)
	{
		base.AppendDetails(builder);
		if (Receiver != null)
		{
			builder.Append(" receiver=(").Append(Receiver).Append(')');
		}
		builder.Append(" params=(").AppendJoin(", ", Parameters).Append(')');
		if (Effects != UhtVerseEffects.None)
		{
			builder.Append(" effects=").Append(Effects.ToString().Replace(" ", "", System.StringComparison.Ordinal));
		}
		foreach (UhtVerseSpecifier specifier in EffectSpecifiers)
		{
			if (!specifier.IsKnown)
			{
				builder.Append(" effect").Append(specifier);
			}
		}
		if (ReturnType != null)
		{
			builder.Append(" returns=").Append(ReturnType.Value.Text);
		}
		if (Body == null)
		{
			builder.Append(" nobody");
		}
	}
}
