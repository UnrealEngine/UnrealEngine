// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse ?t
/// </summary>
/// <param name="valueProperty">Optional value</param>
public sealed class UhtVerseOptionalProperty(UhtVerseProperty valueProperty) : UhtVerseContainerBaseProperty(valueProperty)
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => ValueProperty.AppendCppType(builder.Append("TOptional<")).Append('>');

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtOptionalProperty optionalProperty && ValueProperty.IsExpectedProperty(optionalProperty.ValueProperty);

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName);
		return valueProperty != null ? new UhtOptionalProperty(CreatePropertySettings(outer, sourceName), valueProperty) : null;
	}
}
