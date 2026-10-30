// Copyright Epic Games, Inc. All Rights Reserved.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Options for the p4 label -i command
/// </summary>
[Flags]
public enum UpdateLabelOptions
{
	/// <summary>
	/// No options
	/// </summary>
	None = 0,

	/// <summary>
	/// Create or update a global label from an Edge Server.
	/// </summary>
	Global = 1,
}
