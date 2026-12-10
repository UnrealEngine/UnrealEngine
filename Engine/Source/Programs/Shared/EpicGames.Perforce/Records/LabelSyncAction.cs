// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.Perforce;

/// <summary>
/// Change made to a label by p4 labelsync or p4 tag
/// </summary>
public enum LabelSyncAction
{
	/// <summary>
	/// Unknown value
	/// </summary>
	[PerforceEnum("none")]
	Unknown,

	/// <summary>
	/// The revision was added to the label
	/// </summary>
	[PerforceEnum("added")]
	Added,

	/// <summary>
	/// The label now refers to a different revision of the file
	/// </summary>
	[PerforceEnum("updated")]
	Updated,

	/// <summary>
	/// The file was removed from the label
	/// </summary>
	[PerforceEnum("deleted")]
	Deleted,
}
