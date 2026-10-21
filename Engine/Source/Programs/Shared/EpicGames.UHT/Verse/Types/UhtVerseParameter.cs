// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Parameter of a function or parametric type
/// </summary>
public sealed class UhtVerseParameter
{

	/// <summary>
	/// Name of the parameter.  Null for anonymous parameters such as (:int)
	/// </summary>
	public string? Name { get; set; }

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
	/// Type of the parameter, if specified
	/// </summary>
	public UhtVerseExpression? Type { get; set; }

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
