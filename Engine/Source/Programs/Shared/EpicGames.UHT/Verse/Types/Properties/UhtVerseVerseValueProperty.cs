// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse any or comparable
/// </summary>
public sealed class UhtVerseVerseValueProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("FVerseValue");

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtVerseValueProperty;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtVerseValueProperty(CreatePropertySettings(outer, sourceName));
}
