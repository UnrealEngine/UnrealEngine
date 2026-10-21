// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse string
/// </summary>
public sealed class UhtVerseVerseStringProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("verse::string");
}
