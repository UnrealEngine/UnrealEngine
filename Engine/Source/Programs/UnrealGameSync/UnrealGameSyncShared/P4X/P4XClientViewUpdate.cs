// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealGameSync.P4X;

/// <summary>
/// What <see cref="P4XClientView.Update"/> did with the p4x.clientview.txt of a workspace
/// </summary>
public enum P4XClientViewUpdate
{
	/// <summary>
	/// The file didn't exist: UGS wrote it
	/// </summary>
	Created,

	/// <summary>
	/// UGS had written the file for another sync filter: it wrote it again
	/// </summary>
	Changed,

	/// <summary>
	/// The file already had the client view of the sync filter
	/// </summary>
	Unchanged,

	/// <summary>
	/// The file wasn't written by UGS: it's a client view of its own, which UGS leaves as it is and p4x syncs with
	/// </summary>
	Custom,
}
