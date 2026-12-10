// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse enumerator
/// </summary>
/// <remarks>
/// Construct a new enumerator
/// </remarks>
/// <param name="outer">Containing enumeration</param>
/// <param name="name">Name of the enumerator</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseEnumValue(UhtVerseEnum outer, string name, int lineNumber) : UhtVerseType(outer, name, lineNumber)
{

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => UhtVerseTypeKind.Enumerator;
}
