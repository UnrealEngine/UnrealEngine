// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse logic
/// </summary>
public sealed class UhtVerseBoolProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("bool");
}
