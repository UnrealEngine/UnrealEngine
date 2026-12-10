// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
