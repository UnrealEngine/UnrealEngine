// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Options for the p4 labels command
/// </summary>
[Flags]
public enum LabelsOptions
{
	/// <summary>
	/// No options
	/// </summary>
	None = 0,

	/// <summary>
	/// List all labels, not just labels bound to this server
	/// </summary>
	All = 1,

	/// <summary>
	/// Treat the filter argument as case sensitive
	/// </summary>
	CaseSensitiveFilter = 2,

	/// <summary>
	/// Display the time as well as the date.
	/// </summary>
	WithTimes = 4,

	/// <summary>
	/// List only labels unloaded with p4 unload.
	/// </summary>
	Unloaded = 8,

	/// <summary>
	/// List only labels with the autoreload option set.
	/// </summary>
	AutoReloadOnly = 16,
}
