// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class AlembicHairTranslatorModule : ModuleRules
	{
        public AlembicHairTranslatorModule(ReadOnlyTargetRules Target) : base(Target)
		{
            // The Alembic write path (OArchive/Ogawa) throws on I/O errors, so exceptions must be
            // enabled for the try/catch in the groom exporter to compile and function.
            bEnableExceptions = true;

            PrivateDependencyModuleNames.AddRange(
                new string[]
                {
					"Imath",
                    "AlembicLib",
                    "Core",
                    "Engine",
                    "HairStrandsCore",
                    "HairStrandsEditor",
					"CoreUObject",
                    "UnrealEd"
                });
        }
	}
}
