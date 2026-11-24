// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Utils;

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
	/// <remarks>Like VNI (FNativeInterfaceWriter::WriteCppTupleTypeStr), the C++ type is verse::tuple&lt;T0, T1, ...&gt;
	/// where the elements use their C++ type as structure members (no TVal or TPtr wrapper and not passed by reference).</remarks>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		switch (textType)
		{
			case UhtVersePropertyTextType.CppType:
				{
					charsWritten = 0;
					if (!destination.TryWrite($"verse::tuple<", out int scratchCharsWritten))
					{
						return false;
					}
					destination = destination[scratchCharsWritten..];
					charsWritten += scratchCharsWritten;

					for (int index = 0; index < _types.Count; index++)
					{
						if (!destination.TryWrite($"{(index != 0 ? ", " : "")}{_types[index].CppType}", out scratchCharsWritten))
						{
							return false;
						}
						destination = destination[scratchCharsWritten..];
						charsWritten += scratchCharsWritten;
					}

					if (!destination.TryWrite($">", out scratchCharsWritten))
					{
						return false;
					}
					charsWritten += scratchCharsWritten;
					return true;
				}

			default:
				throw new NotImplementedException("Unexpected property text type");
		}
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

		if (structObj.VerseTupleElementCount != Types.Count)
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

		if (Types.Count == structProperty.ScriptStruct.VerseTupleElementCount)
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

		// Like the Verse VM (FCodeGenerator::CompileType and VTupleType::CreateUStruct), the structure is named by the
		// unqualified FName string of the tuple type (GenerateValidFNameStringFromType).  UVerseStruct::Link finds the
		// tuple type using this name, and like the BPVM, the GUID of the structure is generated from the unqualified name.
		string name = this.GenerateValidFNameString();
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
		// Like the Verse VM (FCodeGenerator::CompileType and VTupleType::CreateUStruct), the structure is named by the
		// unqualified FName string of the tuple type (GenerateValidFNameStringFromType).  UVerseStruct::Link finds the
		// tuple type using this name, and like the BPVM, the GUID of the structure is generated from the unqualified name.
		string name = this.GenerateValidFNameString();
		UhtScriptStruct scriptStruct = UhtScriptStruct.CreateAutoGeneratedTuple(outer.Module.AutoGeneratedHeader, outer.Package, 1, name);

		for (int index = 0; index < _types.Count; index++)
		{
			UhtProperty? element = _types[index].CreateProperty(scriptStruct, $"Elem{index}", GetTemplateArgument(typeTokens, index));
			if (element == null)
			{
				return null;
			}

			// The elements aren't Verse data, so they don't have the TVal, TPtr, or rest value representation of the data
			// containing the tuple, and like Verse, their names aren't mangled
			element.PropertyExportFlags &= ~(UhtPropertyExportFlags.TPtr | UhtPropertyExportFlags.TVal | UhtPropertyExportFlags.IsWrappedInRestValue);
			element.PropertyFlags &= ~EPropertyFlags.VerseOnly;
			element.MacroType = UhtPropertyMacroType.None;
			element.EngineName = element.SourceName;
			element.MetaData.Remove(UhtNames.DisplayName);
			element.TypeExportFlags |= UhtTypeExportFlags.AutoGenerated;
			element.PropertyCategory = UhtPropertyCategory.Member;
			scriptStruct.AddChild(element);
		}
		scriptStruct.AddVerseTuplePaddingDummyIfEmpty();

		UhtStructProperty structProperty = new(CreatePropertySettings(outer, sourceName, typeTokens, null), scriptStruct);
		outer.Module.AutoGeneratedHeader.AddAutoGeneratedType(scriptStruct, structProperty);
		return structProperty;
	}
}
