// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse tuple
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
public sealed class UhtVerseTupleProperty(UhtVerseType outerType) : UhtVerseProperty(outerType)
{	
	private readonly List<UhtVerseProperty> _types = [];

	/// <inheritdoc/>
	public override bool IsPassedByConstReference => true;

	/// <inheritdoc/>
	public override bool IsIncompleteType => _types.Exists(x => x.IsIncompleteType);

	/// <summary>
	/// Collection of the types of the tuple
	/// </summary>
	public IReadOnlyList<UhtVerseProperty> Types => _types;

	/// <inheritdoc/>
	public override IEnumerable<UhtVerseProperty> ChildProperties
	{
		get
		{
			foreach (UhtVerseProperty type in _types)
			{
				yield return type;
			}
		}
	}

	/// <summary>
	/// Add property to the tuple
	/// </summary>
	/// <param name="type"></param>
	public void AddType(UhtVerseProperty type)
	{
		_types.Add(type);
		type.OuterProperty = this;
	}

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		throw new NotImplementedException("tuple TryFormatText not implemented yet");
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.Append("tuple(").AppendVerseTypeCodeList(Types, false, UhtVerseTypeSyntaxPrecedence.List, qualified).Append(')');
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		if (property is not UhtStructProperty structProperty)
		{
			return false;
		}

		UhtScriptStruct structObj = structProperty.ScriptStruct;

		// Should always be marked as a tuple
		if (structProperty.IsStruct)
		{
			return false;
		}

		if (structObj.Properties.Count != Types.Count)
		{
			return false;
		}

		for (int index = 0; index < Types.Count; index++)
		{
			if (!Types[index].IsExpectedProperty(structObj.Properties[index]))
			{
				return false;
			}
		}
		return true;
	}

	/// <inheritdoc/>
	public override void BindToUEProperty(UhtProperty property)
	{
		if (property is not UhtStructProperty structProperty)
		{
			return;
		}

		if (Types.Count == structProperty.ScriptStruct.Properties.Count)
		{
			for (int index = 0; index < Types.Count; index++)
			{
				Types[index].BindToUEProperty(structProperty.ScriptStruct.Properties[index]);
			}
		}

		if (!structProperty.Module.ApplyVerseTypes)
		{
			return;
		}

		string name = this.GenerateQualifiedFNameString();
		UhtScriptStruct scriptStruct = structProperty.ScriptStruct;
		scriptStruct.SourceName = name;
		scriptStruct.EngineName = name;
		scriptStruct.VerseName = name;
	}

	/// <inheritdoc/>
	/// <remarks>Like the header parser (UhtStructProperty.VerseTupleProperty), the elements are template arguments of
	/// verse::tuple&lt;T0, T1, ...&gt;.  The structure of the tuple is created and bound to the property.</remarks>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		throw new NotImplementedException();
	}
}
