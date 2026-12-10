// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.Perforce;

/// <summary>
/// A ticket from the local Perforce tickets file
/// </summary>
/// <param name="ServerAndPort">Server the ticket was issued by</param>
/// <param name="UserName">User the ticket was issued to</param>
/// <param name="Value">The ticket</param>
public sealed record class PerforceTicket(string ServerAndPort, string UserName, string Value)
{
	/// <inheritdoc/>
	public sealed override string ToString()
	{
		return $"{nameof(PerforceTicket)} {{ {nameof(ServerAndPort)} = {ServerAndPort}, {nameof(UserName)} = {UserName} }}";
	}
}
