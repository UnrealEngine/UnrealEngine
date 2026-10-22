// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse array
/// </summary>
/// <param name="valueProperty">Element</param>
public sealed class UhtVerseArrayProperty(UhtVerseProperty valueProperty) : UhtVerseContainerBaseProperty(valueProperty)
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => ValueProperty.AppendCppType(builder.Append("TArray<")).Append('>');

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtArrayProperty arrayProperty && ValueProperty.IsExpectedProperty(arrayProperty.ValueProperty);

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName);
		return valueProperty != null ? new UhtArrayProperty(CreatePropertySettings(outer, sourceName), valueProperty) : null;
	}
}
