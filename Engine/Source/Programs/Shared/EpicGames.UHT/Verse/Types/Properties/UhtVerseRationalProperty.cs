// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse rational
/// </summary>
public sealed class UhtVerseRationalProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("FVerseRational");
}
