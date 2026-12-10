// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A generic, provider-supplied catalog facet — a categorized value the Browse sidebar filters and groups by.
/// <see cref="Value"/> is the filter key; <see cref="Label"/> is the display text (the provider does any
/// shortening, e.g. a depot stream path to its leaf). The catalog renders facet categories generically and knows
/// no specific category.
/// </summary>
record Facet(string Category, string Value, string? Label = null)
{
	/// <summary>Display text — the label when supplied, else the raw value.</summary>
	public string DisplayLabel => Label ?? Value;
}
