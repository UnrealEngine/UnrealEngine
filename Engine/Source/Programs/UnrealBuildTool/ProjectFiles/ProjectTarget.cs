// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// A single targeted (with a TargetFilePath) project within a project.  A project may have any number of targets within it.
	/// in themselves that the project wraps up.
	/// </summary>
	class ProjectTarget : Project
	{
		/// The target rules file path on disk, if we have one
		public FileReference TargetFilePath { get; }

		/// The project file path on disk
		public FileReference ProjectFilePath { get; }

		/// Delegate for creating a rules instance for a given platform/configuration
		public Func<UnrealTargetPlatform, UnrealTargetConfiguration, TargetRules> CreateRulesDelegate { get; }

		/// Delegate for creating a rules instance for a given platform/configuration/architecture
		public Func<UnrealTargetPlatform, UnrealTargetConfiguration, UnrealArch, TargetRules> CreateRulesDelegateWithArch { get;  }

		public string Name => TargetFilePath.GetFileNameWithoutAnyExtensions();

		public override string ToString()
		{
			return TargetFilePath.GetFileNameWithoutExtension();
		}

		public ProjectTarget(
			FileReference targetFilePath,
			FileReference projectFilePath,
			FileReference? unrealProjectFilePath,
			TargetRules? targetRules,
			UnrealTargetPlatform[] supportedPlatforms,
			Func<UnrealTargetPlatform, UnrealTargetConfiguration, TargetRules> createRulesDelegate,
			Func<UnrealTargetPlatform, UnrealTargetConfiguration, UnrealArch, TargetRules> createRulesDelegateWithArch
			)
			: base(supportedPlatforms)
		{
			TargetFilePath = targetFilePath;
			ProjectFilePath = projectFilePath;
			UnrealProjectFilePath = unrealProjectFilePath;
			TargetRules = targetRules;
			CreateRulesDelegate = createRulesDelegate;
			CreateRulesDelegateWithArch = createRulesDelegateWithArch;
		}
	}
}
