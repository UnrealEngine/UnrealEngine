// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

namespace UnrealBuildTool.Rules
{
	public class MetasoundStandardNodes : ModuleRules
	{
		public MetasoundStandardNodes(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange
			(
				new string[]
				{
					"AudioExtensions",
					"Core",
					"MetasoundFrontend",
					"Serialization",
					"SignalProcessing"
				}
			);

			PrivateDependencyModuleNames.AddRange
			(
				new string[]
				{
					"CoreUObject",
					"MetasoundGraphCore"
				}
			);

			NumIncludedBytesPerUnityCPPOverride = 120 * 1024;

			PrivateDefinitions.AddRange(
				new string[]
				{
					"METASOUND_PLUGIN=Metasound",
					"METASOUND_MODULE=MetasoundStandardNodes",
					// Six sites here still take FAudioBuffer's container conversions, because the DSP they
					// call has no TArrayView overload yet. Remove this once UE-391740 lands - see UE-391737.
					"UE_VALIDATE_METASOUND_BUFFER_API=0"
				});
		}
	}
}
