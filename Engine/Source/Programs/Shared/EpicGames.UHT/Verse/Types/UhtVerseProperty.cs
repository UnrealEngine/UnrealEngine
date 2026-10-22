// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;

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

	/// <summary>
	/// Test to see if the given UHT property is the property UHT creates for the C++ type that VNI generates
	/// for this Verse property.
	/// </summary>
	/// <param name="property">UHT property being tested</param>
	/// <returns>True if the property is the expected type.  The default implementation returns false for Verse
	/// properties without a UHT equivalent.</returns>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Naming", "CA1716:Identifiers should not match keywords", Justification = "property is the term used by UHT")]
	public virtual bool IsExpectedProperty(UhtProperty property)
	{
		return false;
	}

	/// <summary>
	/// Create the UHT property for the C++ type that VNI generates for this Verse property.  The property is not
	/// added to the outer.
	/// </summary>
	/// <param name="outer">Class, structure, or function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <returns>The new property.  The default implementation returns null for Verse properties without a UHT
	/// equivalent or when a referenced Verse type isn't bound to a UE type.</returns>
	public virtual UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		return null;
	}

	/// <summary>
	/// Create the settings for a new public member property
	/// </summary>
	/// <param name="outer">Class, structure, or function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <returns>Property settings</returns>
	protected static UhtPropertySettings CreatePropertySettings(UhtType outer, string sourceName)
	{
		UhtPropertySettings settings = new();
		settings.Reset(outer, outer.LineNumber, UhtPropertyCategory.Member, EPropertyFlags.None);
		settings.SourceName = sourceName;
		settings.EngineName = sourceName;
		settings.PropertyFlags |= EPropertyFlags.NativeAccessSpecifierPublic;
		return settings;
	}

	/// <inheritdoc/>
	public override string ToString()
	{
		return AppendCppType(new StringBuilder()).ToString();
	}
}
