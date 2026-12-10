// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.BuildGraph;

/// <summary>
/// Defines an annotation key/value pair for BuildGraph nodes
/// </summary>
public class BgAnnotation
{
	/// <summary>
	/// Name, or key, of the annotation
	/// </summary>
	public string Name { get; set; }

	/// <summary>
	/// Value to be paired with the annotation name
	/// </summary>
	public string Value { get; set; }

	/// <summary>
	/// Constructor
	/// </summary>
	public BgAnnotation(string name, string value)
	{
		Name = name;
		Value = value;
	}
		
	/// <summary>
	/// Simply the annotation name.
	/// </summary>
	public override string ToString()
	{
		return Name;
	}
}