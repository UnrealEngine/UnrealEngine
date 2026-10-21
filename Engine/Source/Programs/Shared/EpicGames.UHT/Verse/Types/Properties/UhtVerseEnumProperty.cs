// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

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
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append(Enum.Name);
}
