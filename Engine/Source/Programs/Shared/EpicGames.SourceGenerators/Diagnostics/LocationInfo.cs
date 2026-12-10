// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.Text;

namespace EpicGames.SourceGenerators.Diagnostics;

/// <summary>
/// A serializable, equatable description of a source location, so diagnostics can be carried through
/// the incremental pipeline without holding a non-equatable <see cref="Location"/>.
/// </summary>
internal readonly record struct LocationInfo(string FilePath, TextSpan TextSpan, LinePositionSpan LineSpan)
{
	public Location ToLocation() => Location.Create(FilePath, TextSpan, LineSpan);

	public static LocationInfo? From(ISymbol symbol)
	{
		foreach (Location location in symbol.Locations)
		{
			if (location.IsInSource)
			{
				return new LocationInfo(location.SourceTree!.FilePath, location.SourceSpan, location.GetLineSpan().Span);
			}
		}
		return null;
	}
}
