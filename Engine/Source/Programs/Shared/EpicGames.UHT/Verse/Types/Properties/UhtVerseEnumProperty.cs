// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse enum
/// </summary>
/// <param name="enumObj">Referenced enumeration</param>
public sealed class UhtVerseEnumProperty(UhtVerseEnum enumObj) : UhtVerseProperty
{
	/// <summary>
	/// Referenced enumeration
	/// </summary>
	public UhtVerseEnum Enum { get; } = enumObj;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append(Enum.UEFieldSourceName);

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property)
	{
		return property is UhtEnumProperty enumProperty && Enum.UEFieldType != null && enumProperty.Enum == Enum.UEFieldType;
	}

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		return Enum.UEFieldType is UhtEnum enumObj ? new UhtEnumProperty(CreatePropertySettings(outer, sourceName), enumObj) : null;
	}
}
