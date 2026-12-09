// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public VisionOS functions exposed to UAT
	/// </summary>
	public static class VisionOSExports
	{
		/// <summary>
		/// 
		/// </summary>
		/// <param name="config"></param>
		/// <param name="projectFile"></param>
		/// <param name="inProjectName"></param>
		/// <param name="inProjectDirectory"></param>
		/// <param name="executable"></param>
		/// <param name="inEngineDir"></param>
		/// <param name="forDistribution"></param>
		/// <param name="cookFlavor"></param>
		/// <param name="isDataDeploy"></param>
		/// <param name="createStubIPA"></param>
		/// <param name="buildReceiptFileName"></param>
		/// <param name="logger"></param>
		/// <returns></returns>
		public static bool PrepForUATPackageOrDeploy(UnrealTargetConfiguration config, FileReference projectFile, string inProjectName, DirectoryReference inProjectDirectory, FileReference executable, DirectoryReference inEngineDir, bool forDistribution, string cookFlavor, bool isDataDeploy, bool createStubIPA, FileReference buildReceiptFileName, ILogger logger)
		{
			TargetReceipt receipt = TargetReceipt.Read(buildReceiptFileName);
			return new UEDeployVisionOS(logger).PrepForUATPackageOrDeploy(config, projectFile, inProjectName, inProjectDirectory.FullName, executable, inEngineDir.FullName, createStubIPA, receipt);
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="projectFile"></param>
		/// <param name="config"></param>
		/// <param name="projectDirectory"></param>
		/// <param name="isUnrealGame"></param>
		/// <param name="gameName"></param>
		/// <param name="isClient"></param>
		/// <param name="projectName"></param>
		/// <param name="inEngineDir"></param>
		/// <param name="appDirectory"></param>
		/// <param name="receipt"></param>
		/// <param name="logger"></param>
		/// <returns></returns>
		public static bool GeneratePList(FileReference projectFile, UnrealTargetConfiguration config, DirectoryReference projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, DirectoryReference inEngineDir, DirectoryReference appDirectory, TargetReceipt receipt, ILogger logger)
		{
			return new UEDeployVisionOS(logger).GeneratePList(projectFile, config, projectDirectory.FullName, isUnrealGame, gameName, isClient, projectName, inEngineDir.FullName, appDirectory.FullName, receipt);
		}
	}
}
