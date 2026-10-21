// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse float
/// </summary>
public sealed class UhtVerseDoubleProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("double");
}
