// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.Perforce;

/// <summary>
/// Optionally implemented by a connection that keeps a session open to the server, and so can lose it. Not part of
/// <see cref="IPerforceConnection"/>, so existing implementations are unaffected.
/// </summary>
public interface IPerforceConnectionStatus
{
	/// <summary>
	/// Whether the connection to the server was dropped. Cancelling a running command drops it, and so can a network failure
	/// or the server closing the session. Every later command then fails, so open a new connection. Updated after each command.
	/// </summary>
	bool IsDropped { get; }
}
