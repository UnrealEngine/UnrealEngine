// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse string
/// </summary>
public sealed class UhtVerseVerseStringProperty : UhtVerseProperty
{
	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("verse::string");

	/// <inheritdoc/>
	public override bool IsExpectedProperty(UhtProperty property) => property is UhtVerseStringProperty;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtVerseStringProperty(CreatePropertySettings(outer, sourceName));
}
