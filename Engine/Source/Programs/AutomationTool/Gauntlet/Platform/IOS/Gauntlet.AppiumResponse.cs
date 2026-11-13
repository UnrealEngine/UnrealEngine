// Copyright Epic Games, Inc. All Rights Reserved.

#nullable enable

namespace Gauntlet;

/// <summary>
/// The body of a WebDriver response: the command's result, or an <see cref="AppiumError"/> when it failed.
/// </summary>
/// <typeparam name="T">The type of the command's result</typeparam>
internal sealed record AppiumResponse<T>
{
	public T? Value { get; init; }
}
