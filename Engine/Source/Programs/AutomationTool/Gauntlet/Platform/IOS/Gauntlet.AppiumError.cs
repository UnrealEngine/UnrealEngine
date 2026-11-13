// Copyright Epic Games, Inc. All Rights Reserved.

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
