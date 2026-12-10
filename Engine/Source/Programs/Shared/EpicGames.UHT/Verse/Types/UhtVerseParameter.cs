// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types.Properties;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Parameter of a function or parametric type
/// </summary>
public sealed class UhtVerseParameter : UhtResolvable
{

	/// <summary>
	/// Name of the parameter.  Null for anonymous parameters such as (:int)
	/// </summary>
	public string? Name { get; set; }

	/// <summary>
	/// Optional qualifier from the (qualifier:)Name syntax, i.e. "local" for (local:)Name
	/// </summary>
	public string? Qualifier { get; set; }

	/// <summary>
	/// If named, this is the symbol index of the name
	/// </summary>
	public int NameIndex { get; set; } = -1;

	/// <summary>
	/// True if this is a named parameter (?Name:type = default)
	/// </summary>
	public bool IsNamed { get; set; }

	/// <summary>
	/// Specifiers attached to the parameter name
	/// </summary>
	public List<UhtVerseSpecifier> Specifiers { get; } = [];

	/// <summary>
	/// Elements of a tuple pattern, i.e. (?X:int=1, ?Y:int=1) in SumThree(U:int, (?X:int=1, ?Y:int=1)).  Null if the
	/// parameter isn't a pattern.  A pattern doesn't have a name or type of its own.
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Keeping writable for now")]
	public List<UhtVerseParameter>? Elements { get; set; }

	#region Property resolution support
	/// <inheritdoc/>
	protected override void ResolveChildren(UhtResolvePhase phase)
	{
		// Don't iterate through the elements
		Property?.Resolve(phase);
	}

	/// <summary>
	/// Create the property for this parameter
	/// </summary>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	/// <param name="function">Owning function</param>
	/// <returns></returns>
	public bool CreateProperty(IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseFunction function)
	{

		// The type of a tuple pattern is a tuple of the types of its elements, except a single element only groups the element
		if (Elements != null)
		{
			bool elementsCreated = true;
			foreach (UhtVerseParameter element in Elements)
			{
				elementsCreated &= element.CreateProperty(verseSymbolTable, function);
			}

			if (elementsCreated)
			{
				if (Elements.Count == 1)
				{
					Property = Elements[0].Property!;
				}
				else
				{
					UhtVerseTupleProperty tupleProperty = new(function);
					foreach (UhtVerseParameter element in Elements)
					{
						tupleProperty.AddType(element.Property!);
					}
					Property = tupleProperty;
				}
			}
			return elementsCreated;
		}

		if (Type != null)
		{
			// A where clause (i.e. Values:[]t where t:type) declares type variables and isn't part of the type.  Strip off the where clause
			(StringView typeText, StringView? _) = UhtVerseTypeParts.SplitWhereClause(Type.Value.Text);
			UhtVerseExpression type = new(typeText, Type.Value.LineNumber, Type.Value.InputStartPos);
			Property = UhtVersePropertyFactory.CreateProperty(verseSymbolTable, type, function, function);
		}
		else if (Text.Text.Length != 0)
		{
			Property = UhtVersePropertyFactory.CreateProperty(verseSymbolTable, Text, function, function);
		}
		else
		{
			function.LogError($"Verse parameter \"{Name}\" does not have a type");
			return false;
		}

		// Like VNI (FNativeInterfaceWriter::WriteParamStr), only parameters with a default value are passed as an option
		// (TOptional<T> const&) since the caller may omit them.  Named parameters without a default use the type itself.
		if (Property != null && DefaultValue != null)
		{
			Property = new UhtVerseOptionalProperty(function, Property);
		}
		return Property != null;
	}
	#endregion

	/// <summary>
	/// The parameter itself, or for a tuple pattern, the elements of the pattern flattened in declaration order.  VNI
	/// passes each of these as a separate C++ argument, so SumThree(U:int, (?X:int=1, ?Y:int=1)) has three arguments.
	/// </summary>
	public IEnumerable<UhtVerseParameter> LeafParameters
	{
		get
		{
			if (Elements == null)
			{
				yield return this;
				yield break;
			}
			foreach (UhtVerseParameter element in Elements)
			{
				foreach (UhtVerseParameter leaf in element.LeafParameters)
				{
					yield return leaf;
				}
			}
		}
	}

	/// <summary>
	/// The parameter with any single element patterns removed.  Like parenthesis in an expression, a pattern with one
	/// element only groups the element, i.e. (Z:int) is Z:int.
	/// </summary>
	public UhtVerseParameter Ungrouped
	{
		get
		{
			UhtVerseParameter parameter = this;
			while (parameter.Elements is { Count: 1 })
			{
				parameter = parameter.Elements[0];
			}
			return parameter;
		}
	}

	/// <summary>
	/// Type of the parameter, if specified
	/// </summary>
	public UhtVerseExpression? Type { get; set; }

	/// <summary>
	/// Property associated with the parameter's type
	/// </summary>
	public UhtVerseProperty? Property { get; internal set; }

	/// <summary>
	/// Default value of the parameter, if specified
	/// </summary>
	public UhtVerseExpression? DefaultValue { get; set; }

	/// <summary>
	/// Full text of the parameter
	/// </summary>
	public UhtVerseExpression Text { get; set; }

	/// <summary>
	/// Line number of the parameter
	/// </summary>
	public int LineNumber { get; set; }

	/// <inheritdoc/>
	public override string ToString()
	{
		return Text.ToString();
	}
}
