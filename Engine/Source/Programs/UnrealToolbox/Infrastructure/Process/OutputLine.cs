// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox;

/// <summary>A single line of captured process output, tagged with its source stream.</summary>
public record OutputLine(string Text, OutputSource Source);

/// <summary>Identifies whether an output line came from stdout or stderr.</summary>
public enum OutputSource
{
	/// <summary>Standard output.</summary>
	StdOut,

	/// <summary>Standard error.</summary>
	StdErr
}
