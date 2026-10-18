// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class VisionOSProjectGenerator : IOSProjectGenerator
	{
		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="arguments">Command line arguments passed to the project generator</param>
		/// <param name="logger">Logger for output</param>
		public VisionOSProjectGenerator(CommandLineArguments arguments, ILogger logger)
			: base(arguments, logger)
		{
		}

		/// <summary>
		/// Enumerate all the platforms that this generator supports
		/// </summary>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms()
		{
			yield return UnrealTargetPlatform.VisionOS;
		}
	}
}
