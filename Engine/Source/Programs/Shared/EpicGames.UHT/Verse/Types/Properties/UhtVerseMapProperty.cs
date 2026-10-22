// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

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

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property)
	{
		return property is UhtMapProperty mapProperty && KeyProperty.IsExpectedProperty(mapProperty.KeyProperty) && ValueProperty.IsExpectedProperty(mapProperty.ValueProperty);
	}

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtProperty? keyProperty = KeyProperty.CreateProperty(outer, sourceName);
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName);
		return keyProperty != null && valueProperty != null ? new UhtMapProperty(CreatePropertySettings(outer, sourceName), keyProperty, valueProperty) : null;
	}
}
