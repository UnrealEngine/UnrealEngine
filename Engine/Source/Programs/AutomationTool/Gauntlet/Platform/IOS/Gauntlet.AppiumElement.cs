// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System.Text.Json.Serialization;

namespace Gauntlet;

/// <summary>
/// A WebDriver element reference, the result of the element commands.
/// </summary>
internal sealed record AppiumElement
{
	/// <summary>
	/// The element's ID, under the key the W3C WebDriver specification fixes for element references.
	/// </summary>
	[JsonPropertyName("element-6066-11e4-a52e-4f735466cecf")]
	public required string Id { get; init; }
}
