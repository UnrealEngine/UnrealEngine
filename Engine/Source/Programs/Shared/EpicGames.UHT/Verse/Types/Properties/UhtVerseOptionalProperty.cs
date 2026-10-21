// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse ?t
/// </summary>
/// <param name="valueProperty">Optional value</param>
public sealed class UhtVerseOptionalProperty(UhtVerseProperty valueProperty) : UhtVerseContainerBaseProperty(valueProperty)
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => ValueProperty.AppendCppType(builder.Append("TOptional<")).Append('>');
}
