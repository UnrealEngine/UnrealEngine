// Copyright Epic Games, Inc. All Rights Reserved.

#nullable enable

namespace Gauntlet;

/// <summary>
/// The result of a WebDriver New Session command.
/// </summary>
internal sealed record AppiumNewSession
{
	public required string SessionId { get; init; }
}
