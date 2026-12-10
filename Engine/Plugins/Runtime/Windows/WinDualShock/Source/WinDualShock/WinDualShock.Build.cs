// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.CodeAnalysis;
using System;
using System.Reflection;

namespace UnrealBuildTool.Rules
{
	public class WinDualShock : ModuleRules
	{
		public WinDualShock(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"ApplicationCore",
					"Engine",
					"Slate",
					"InputDevice",
					"AudioMixerCore",
					"AudioMixer",
					"AudioExtensions",
					"Projects"
			});

			// Use reflection to allow type not to exist if console code is not present
			System.Type LibScePadType = System.Type.GetType("LibScePad");
			bool bHasSupport = false;
			string PlatformName = "";
			if (LibScePadType != null && Target.Architecture != UnrealArch.Arm64)
			{
				MethodInfo GetPadLibLocationMethod = LibScePadType.GetMethod("GetPadLibLocation");
				object[] GetPadLibLocationMethodParams = new object[] { EngineDirectory, Target.WindowsPlatform.Compiler, null };
				bHasSupport = (bool)GetPadLibLocationMethod.Invoke(null, GetPadLibLocationMethodParams);
				PlatformName = (string)LibScePadType.GetMethod("GetPlatformName").Invoke(null, new object[] { EngineDirectory, Target.WindowsPlatform.Compiler });

				// now verify a platform that uses ScePad is allowed for this target - first convert the PlatformName to UTP object, 
				// then ask if the platform is opted in
				UnrealTargetPlatform TargetPlatform;
				if (!UnrealTargetPlatform.TryParse(PlatformName, out TargetPlatform) || !Target.IsPlatformOptedIn(TargetPlatform))
				{
					bHasSupport = false;
				}

				if (bHasSupport)
				{
					ExtraRootPath = ("LibScePad", (string)GetPadLibLocationMethodParams[2]);

					AddEngineThirdPartyPrivateStaticDependencies(Target,
						"LibScePad",
						"XAudio2_9"
					);
					string[] Includes = new string[2];
					Includes[0] = "ApplicationCore_Sony";
					Includes[1] = "ApplicationCore_" + PlatformName;
					PrivateIncludePathModuleNames.AddRange(Includes);
					
					string[] ControllerSourceDirs = (string[])LibScePadType.GetMethod("GetControllerSourceDirectories").Invoke(null, new object[] { EngineDirectory, Target.WindowsPlatform.Compiler });
					foreach (string ControllerSourceDir in ControllerSourceDirs)
					{
						ConditionalAddModuleDirectory(new DirectoryReference(ControllerSourceDir));
						AllowedRestrictedFolders.Add(ControllerSourceDir);
					}
				}
			}

			PublicDefinitions.Add("DUALSHOCK4_SUPPORT=" + (bHasSupport ? "1" : "0"));
			PublicDefinitions.Add("DUALSENSE_SUPPORT=" + (PlatformName.Equals("PS5") ? "1" : "0"));
		}
	}
}