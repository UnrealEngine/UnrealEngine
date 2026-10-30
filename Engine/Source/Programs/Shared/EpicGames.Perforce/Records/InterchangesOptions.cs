// Copyright Epic Games, Inc. All Rights Reserved.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Options for the p4 interchanges command
/// </summary>
[Flags]
public enum InterchangesOptions
{
	/// <summary>
	/// No options
	/// </summary>
	None = 0,

	/// <summary>
	/// List the individual files that require integration.
	/// </summary>
	ListFiles = 1,

	/// <summary>
	/// Include the full text of the changelist descriptions.
	/// </summary>
	LongDescriptions = 2,

	/// <summary>
	/// Reverse the direction of the mapping.
	/// </summary>
	Reverse = 4,

	/// <summary>
	/// Display the time as well as the date.
	/// </summary>
	WithTimes = 8,

	/// <summary>
	/// Ignore the expected flow of a stream, or use the underlying real stream of a virtual stream.
	/// </summary>
	IgnoreStreamFlow = 16,
}
