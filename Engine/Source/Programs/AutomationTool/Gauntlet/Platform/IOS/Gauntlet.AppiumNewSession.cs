// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

namespace Gauntlet;

/// <summary>
/// The result of a WebDriver New Session command.
/// </summary>
internal sealed record AppiumNewSession
{
	public required string SessionId { get; init; }
}
