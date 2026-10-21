// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse [k]v or weak_map(k, v)
/// </summary>
/// <param name="keyProperty">Key</param>
/// <param name="valueProperty">Value</param>
public sealed class UhtVerseMapProperty(UhtVerseProperty keyProperty, UhtVerseProperty valueProperty) : UhtVerseContainerBaseProperty(valueProperty)
{
	/// <summary>
	/// Key property
	/// </summary>
	public UhtVerseProperty KeyProperty { get; } = keyProperty;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder)
	{
		builder.Append("TMap<");
		KeyProperty.AppendCppType(builder).Append(", ");
		return ValueProperty.AppendCppType(builder).Append('>');
	}
}
