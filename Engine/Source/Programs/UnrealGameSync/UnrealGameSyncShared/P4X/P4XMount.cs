// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealGameSync.P4X;

/// <summary>
/// A virtual workspace the p4x service has mounted, as its virtual drive manifest describes it
/// </summary>
/// <param name="Id">Names the workspace for the service: its server and client, eg. "perforce:1666/user_desktop_Main"</param>
/// <param name="Root">Where the workspace is mounted: a drive root or a folder</param>
/// <param name="Name">The label of the mount, for people; null when the manifest has none</param>
/// <param name="Ready">Whether the mount can be read: false while the service is still mounting it</param>
/// <param name="ProcessId">The process of the service</param>
public sealed record P4XMount(string Id, DirectoryReference Root, string? Name, bool Ready, int ProcessId)
{
	/// <summary>
	/// The client of the workspace: what follows the last '/' of <see cref="Id"/>
	/// </summary>
	public string ClientName => Id.Substring(Id.LastIndexOf('/') + 1);
}
