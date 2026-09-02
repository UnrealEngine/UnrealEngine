using UnrealBuildTool;
using System;
using System.IO;

public class Flatbuffers : ModuleRules
{
    public Flatbuffers(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		// Includes
		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, "flatbuffers-24.3.25", "include"));

		// On PS4/PS5, flatbuffers fails to compile: its util.h reads from a std::istringstream, but
		// those platforms' libc++ has a broken stream operator>>. Switching them to the printf-based
		// text helpers (FLATBUFFERS_PREFER_PRINTF) sidesteps the stream code.
		string PlatformName = Target.Platform.ToString();
		if (PlatformName == "PS4" || PlatformName == "PS5")
		{
			PublicDefinitions.Add("FLATBUFFERS_PREFER_PRINTF=1");
		}
    }
}
