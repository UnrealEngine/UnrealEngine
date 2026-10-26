// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Utils;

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
	/// Check to see if this function overrides a base function</summary>
	/// <remarks>
	/// This mirrors LinkFunctionOverride in the uLang compiler:
	/// <list type="bullet">
	/// <item><description>A function qualified with its own class, (this_class:)F, is explicitly new and doesn't override anything.</description></item>
	/// <item><description>Functions in interfaces don't override.</description></item>
	/// <item><description>A function qualified with a base, (base:)F, only overrides functions originally defined in that base.</description></item>
	/// <item><description>The compiler selects between inherited overloads by testing if the signature is a subtype.  Without
	/// types, the overloads are selected by the number of parameters and then by the text of the parameter types.</description></item>
	/// </list>
	/// </remarks>
	private void ResolveOverride()
	{
		if (Outer is not UhtVerseClass outerClass || outerClass.ClassKind == UhtVerseClassKind.Interface)
		{
			return;
		}

		// Resolve the qualifier.  The qualifier is resolved from within the class.
		UhtVerseClass? qualifierClass = null;
		if (Qualifier != null)
		{
			const UhtVerseFindOptions FindOptions = UhtVerseFindOptions.Class | UhtVerseFindOptions.Struct | UhtVerseFindOptions.Interface;
			qualifierClass = (UhtVerseClass?)Session.VerseSymbolTable.FindType(this, FindOptions, Qualifier, this);
			if (qualifierClass == outerClass)
			{
				return;
			}
		}

		List<UhtVerseFunction> candidates = outerClass.FindInheritedMembers<UhtVerseFunction>(NameIndex);
		if (qualifierClass != null)
		{
			candidates.RemoveAll(x => x.BaseOverriddenDefinition.Outer != qualifierClass);
		}

		// Select between overloads.
		if (candidates.Count > 1)
		{
			candidates.RemoveAll(x => Parameters.Count != x.Parameters.Count);
		}
		if (candidates.Count > 1)
		{
			candidates.RemoveAll(x => !HasSameParameterTypes(x));
		}
		OverriddenDefinition = candidates.Count == 1 ? candidates[0] : null;
	}

	private bool HasSameParameterTypes(UhtVerseFunction other)
	{
		if (Parameters.Count != other.Parameters.Count)
		{
			return false;
		}
		for (int index = 0; index < Parameters.Count; index++)
		{
			string? type = Parameters[index].Type?.Text.ToString().Trim();
			string? otherType = other.Parameters[index].Type?.Text.ToString().Trim();
			if (!System.String.Equals(type, otherType, System.StringComparison.Ordinal))
			{
				return false;
			}
		}
		return true;
	}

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
