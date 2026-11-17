// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Base for Verse containers such as arrays and dictionaries
/// </summary>
public abstract class UhtVerseContainerBaseProperty : UhtVerseProperty
{
	/// <summary>
	/// Contained value property
	/// </summary>
	public UhtVerseProperty ValueProperty { get; }

	/// <inheritdoc/>
	public override bool IsIncompleteType => ValueProperty.IsIncompleteType;

	/// <inheritdoc/>
	public override IEnumerable<UhtVerseProperty> ChildProperties
	{
		get
		{
			yield return ValueProperty;
		}
	}

	/// <summary>
	/// Construct a new instance of this property type
	/// </summary>
	/// <param name="outerType">Verse type containing the type expression the property was created from</param>
	/// <param name="valueProperty">Contained value property</param>
	protected UhtVerseContainerBaseProperty(UhtVerseType outerType, UhtVerseProperty valueProperty) : base(outerType)
	{
		ValueProperty = valueProperty;
		ValueProperty.OuterProperty = this;
	}
}
