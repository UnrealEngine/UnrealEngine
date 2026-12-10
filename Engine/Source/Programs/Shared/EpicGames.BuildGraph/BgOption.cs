// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.BuildGraph;

/// <summary>
/// Represents a graph option. These are expanded during preprocessing, but are retained in order to display help messages.
/// </summary>
public class BgOption
{
	/// <summary>
	/// Name of this option
	/// </summary>
	public string Name { get; }

	/// <summary>
	/// Description for this option
	/// </summary>
	public string? Description { get; set; }

	/// <summary>
	/// Default value for the option
	/// </summary>
	public string DefaultValue { get; set; } = String.Empty;

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">The name of this option</param>
	public BgOption(string name)
	{
		Name = name;
	}

	/// <summary>
	/// Returns a name of this option for debugging
	/// </summary>
	/// <returns>Name of the option</returns>
	public override string ToString()
	{
		return Name;
	}
}
