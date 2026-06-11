// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class VerseStateTree : ModuleRules
	{
		public VerseStateTree(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);
						
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;
			bAllowUETypesInNamespaces = true;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"VerseNative",
				}
			);
		}
	}
}
