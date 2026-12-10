// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

namespace Gauntlet;

/// <summary>
/// The result of a failed WebDriver command.
/// </summary>
internal sealed record AppiumError
{
	/// <summary>
	/// The W3C error code, such as <see cref="AppiumException.NoSuchAlert"/>.
	/// </summary>
	public required string Error { get; init; }

	public required string Message { get; init; }
}
