// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Minimal representation of a property created from a Verse type.  
/// </summary>
public abstract class UhtVerseProperty
{
	/// <summary>
	/// Append the cpp type that VNI generates for the property
	/// </summary>
	/// <param name="builder">Destination builder</param>
	/// <returns>Destination builder</returns>
	public abstract StringBuilder AppendCppType(StringBuilder builder);

	/// <inheritdoc/>
	public override string ToString()
	{
		return AppendCppType(new StringBuilder()).ToString();
	}
}
