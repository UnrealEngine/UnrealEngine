// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool;

/// <summary>
/// Defines the action's support for artifacts
/// </summary>
[Flags]
internal enum ArtifactMode : byte
{

	/// <summary>
	/// Cached artifacts aren't enabled
	/// </summary>
	None = 0,

	/// <summary>
	/// If set, the outputs should be cached but respect the flags below
	/// </summary>
	Enabled = 1 << 0,

	/// <summary>
	/// Absolute file paths must be used when recording inputs and outputs
	/// </summary>
	AbsolutePath = 1 << 1,

	/// <summary>
	/// For actions that can't be cached, by setting this flag, the inputs for the action in question
	/// will be used as additional inputs for any action that references outputs of this action.  
	/// For example, PCH files shouldn't be cached, but compiles that use the PCH should still be 
	/// valid if consider the inputs used to create the PCH file.
	/// </summary>
	PropagateInputs = 1 << 2,
}
