// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Options for a label
/// </summary>
[Flags]
public enum LabelOptions
{
	/// <summary>
	/// No options are set
	/// </summary>
	None = 0,

	/// <summary>
	/// Only the owner can change the specification or run labelsync, and the label cannot be deleted.
	/// </summary>
	[PerforceEnum("locked")]
	Locked = 1,

	/// <summary>
	/// Opposite of Locked.
	/// </summary>
	[PerforceEnum("unlocked")]
	Unlocked = 2,

	/// <summary>
	/// Revisions of a static label are stored in the unload depot.
	/// </summary>
	[PerforceEnum("autoreload")]
	AutoReload = 4,

	/// <summary>
	/// Revisions of a static label are stored in the db.label table.
	/// </summary>
	[PerforceEnum("noautoreload")]
	NoAutoReload = 8,
}
