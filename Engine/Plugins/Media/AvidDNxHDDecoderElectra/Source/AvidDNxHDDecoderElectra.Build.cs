// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class AvidDNxHDDecoderElectra : ModuleRules
	{
		public AvidDNxHDDecoderElectra(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"Projects",
					"ElectraBase",
					"ElectraSamples",
					"ElectraCodecFactory",
					"ElectraDecoders"
				});

			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PublicDependencyModuleNames.AddRange(
					new string[]
					{
						"DNxHR",
						//"DNxUncompressed",
					}
				);

				AddEngineThirdPartyPrivateStaticDependencies(Target, "DX12");
			}
		}
	}
}
