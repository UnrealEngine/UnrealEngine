// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool;

/// <summary>
/// Attribute which can be applied to a ModuleRules-derived class to declare a set of files to watch
/// </summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = true)]
public sealed class FileSetWatchAttribute : Attribute
{
	/// <summary>
	/// Reserved meta group key used by ModuleRules.GetFileSetWatchGroups to hold every opted-in module's
	/// Build.cs file. Not a real watch group, so it cannot be used as a group name.
	/// </summary>
	public const string ModuleGroup = "_module";

	/// <summary>
	/// Initialize the attribute with one or more file globs to watch, relative from the module root
	/// </summary>
	/// <param name="group">The watch group</param>
	/// <param name="glob">A file glob to watch</param>
	/// <param name="additionalGlobs">Additional file globs to watch</param>
	public FileSetWatchAttribute(string group, string glob, params string[] additionalGlobs)
	{
		ArgumentException.ThrowIfNullOrWhiteSpace(group);
		ArgumentException.ThrowIfNullOrWhiteSpace(glob);

		if (group == ModuleGroup)
		{
			throw new ArgumentException($"'{ModuleGroup}' is a reserved FileSetWatch group name", nameof(group));
		}

		Group = group;
		Glob = glob;
		AdditionalGlobs = additionalGlobs;
	}

	/// <summary>
	/// Watch group
	/// </summary>
	public string Group { get; }

	/// <summary>
	/// The file glob to watch
	/// </summary>
	public string Glob { get; }

	/// <summary>
	/// Additional file globs to watch
	/// </summary>
	public string[] AdditionalGlobs { get; }
}
