// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool;

/// <summary>
/// Enumerates build action types.
/// </summary>
internal enum ActionType
{
	BuildProject,

	GatherModuleDependencies,

	CompileModuleInterface,

	Compile,

	CreateAppBundle,

	GenerateDebugInfo,

	Link,

	WriteMetadata,

	PostBuildStep,

	ParseTimingInfo,
}
