// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool;
using UnrealBuildTool.GenerateDocumentation;

// No need for us to be CLS compliant, we get a warning if we don't declare it.
[assembly: CLSCompliant(false)]

ILogger logger = Log.Logger;

try
{
	CommandLineArguments commandLineArgs = new(args);
	GenerateDocumentationArgs typedArgs = commandLineArgs.ApplyTo<GenerateDocumentationArgs>(logger);
	commandLineArgs.CheckAllArgumentsUsed(logger);

	DocumentationType type = typedArgs.Type;
	FileReference outputFile = typedArgs.OutputFile;

	switch (type)
	{
		case DocumentationType.BuildConfiguration:
			XmlConfigDocumentation.WriteDocumentation(outputFile, logger);
			break;
		case DocumentationType.ModuleRules:
			RulesDocumentation.WriteDocumentation(typeof(ModuleRules), outputFile, logger);
			break;
		case DocumentationType.TargetRules:
			RulesDocumentation.WriteDocumentation(typeof(TargetRules), outputFile, logger);
			break;
		default:
			throw new BuildLogEventException("Invalid documentation type: {Type}", type);
	}

	return 0;
}
catch (Exception ex)
{
	ex.LogException(logger);
	return 1;
}
