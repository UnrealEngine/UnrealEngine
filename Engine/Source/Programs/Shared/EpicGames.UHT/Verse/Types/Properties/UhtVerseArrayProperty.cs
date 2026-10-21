// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse array
/// </summary>
/// <param name="valueProperty">Element</param>
public sealed class UhtVerseArrayProperty(UhtVerseProperty valueProperty) : UhtVerseContainerBaseProperty(valueProperty)
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => ValueProperty.AppendCppType(builder.Append("TArray<")).Append('>');
}
