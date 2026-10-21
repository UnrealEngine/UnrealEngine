// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse tuple
/// </summary>
public sealed class UhtVerseTupleProperty : UhtVerseProperty
{

	/// <summary>
	/// Collection of the types of the tuple
	/// </summary>
	public List<UhtVerseProperty> Types { get; } = [];

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder) => builder.Append("tuple");
}
