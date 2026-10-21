// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Base for Verse containers such as arrays and dictionaries
/// </summary>
/// <param name="valueProperty">Contained value property</param>
public abstract class UhtVerseContainerBaseProperty(UhtVerseProperty valueProperty) : UhtVerseProperty
{
	/// <summary>
	/// Contained value property
	/// </summary>
	public UhtVerseProperty ValueProperty { get; } = valueProperty;
}
