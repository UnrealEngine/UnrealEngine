// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using AutomationTool;
using AutomationUtils;
using EpicGames.Core;
using EpicGames.Serialization;
using Gauntlet;

namespace UE
{
	public class CookSinglePackageByTheBook : CookByTheBookEditor
	{
		private const string GeneratedFolder = "_Generated_";
		private const string MapExtension = ".umap";
		private const string AssetExtension = ".uasset";
		private readonly string Map;
		private readonly bool IsWorldPartitionMap;
		private bool bZenLaunchAttempted;
		private string LastOplogReadFailure;

		public CookSinglePackageByTheBook(UnrealTestContext InContext) : base(InContext)
		{
			Map = Context.TestParams.ParseValue("map", string.Empty);
			IsWorldPartitionMap = Context.TestParams.ParseParam("worldpartitionmap");
			BaseEditorCommandLine += $" -map={Map} -cooksinglepackagenorefs";
		}

		public override bool StartTest(int Pass, int InNumPasses)
		{
			bool IsStarted = base.StartTest(Pass, InNumPasses);

			if (string.IsNullOrEmpty(Map))
			{
				ReportError("A map is not set");
				CompleteTest(TestResult.Failed);
			}

			return IsStarted;
		}

		protected override bool IsCookedContentPlacedCorrectly()
		{
			if (!Checker.HasValidated(CookingCompleteKey))
			{
				return false;
			}

			if (!TryReadCookedPackageFiles(out List<string> CookedPackageFiles, out string FailureReason))
			{
				// Not a failure yet: the validation is retried until the test times out. Logged once per distinct reason.
				if (FailureReason != LastOplogReadFailure)
				{
					LastOplogReadFailure = FailureReason;
					ReportInfo($"Could not read the cooked packages from the Zen oplog: {FailureReason}");
				}
				return false;
			}

			bool bIsSinglePackageCorrect = IsSinglePackageCorrect(CookedPackageFiles);

			return IsWorldPartitionMap
				? bIsSinglePackageCorrect && AreStreamingPartsCorrect(CookedPackageFiles)
				: bIsSinglePackageCorrect && AreNoOtherMapPackagesCooked(CookedPackageFiles);
		}

		/// <summary>
		/// Reads the cooked-directory-relative filename of every package file in the oplog that the cook wrote.
		/// </summary>
		private bool TryReadCookedPackageFiles(out List<string> OutCookedPackageFiles, out string OutFailureReason)
		{
			OutCookedPackageFiles = [];
			OutFailureReason = null;

			FileReference ProjectStoreFile = FileReference.Combine(new DirectoryReference(GetSavedCookedPlatformPath()), "ue.projectstore");
			if (!FileReference.Exists(ProjectStoreFile))
			{
				OutFailureReason = $"the cook did not write {ProjectStoreFile}";
				return false;
			}

			try
			{
				ZenOplogReader Oplog = ZenOplogReader.FromProjectStore(ProjectStoreFile);
				if (!ZenUtils.IsZenServerRunning(Oplog.SocketHostNameAndPort))
				{
					// The zenserver the cook launched exits with it unless another process is sponsoring it.
					if (!bZenLaunchAttempted)
					{
						bZenLaunchAttempted = true;
						ZenUtils.ZenLaunch(Context.Options.ProjectPath);
					}
					if (!ZenUtils.IsZenServerRunning(Oplog.SocketHostNameAndPort))
					{
						OutFailureReason = $"zenserver is not running at {Oplog.SocketHostNameAndPort}";
						return false;
					}
				}

				foreach (CbField Entry in Oplog.ReadEntries(bTrimByReferencedSet: false, FieldFilter: "key,packagedata"))
				{
					// Ops without package data are the cook's bookkeeping, not cooked packages.
					foreach (CbField PackageFile in Entry.AsObject()["packagedata"].AsArray())
					{
						OutCookedPackageFiles.Add(PackageFile.AsObject()["filename"].AsString());
					}
				}
				return true;
			}
			catch (Exception Ex) when (Ex is AutomationException or JsonException or IOException)
			{
				OutFailureReason = Ex.Message;
				return false;
			}
		}

		private bool IsSinglePackageCorrect(List<string> CookedPackageFiles)
		{
			string[] MapFiles = CookedPackageFiles.Where(IsTargetMap).ToArray();
			bool bAnyAssetCooked = CookedPackageFiles.Any(File => File.EndsWith(AssetExtension, StringComparison.OrdinalIgnoreCase));

			bool IsSinglePackageCorrect = MapFiles.Length == 1 && !bAnyAssetCooked;

			if (IsSinglePackageCorrect)
			{
				ReportInfo($"The target package is cooked and correct: {GetFileNames(MapFiles)}");
			}

			return IsSinglePackageCorrect;
		}

		private bool AreStreamingPartsCorrect(List<string> CookedPackageFiles)
		{
			string[] StreamingParts = FindOtherMapPackageFiles(CookedPackageFiles);

			bool AreStreamingPartsCorrect = StreamingParts.Any() &&
			                                StreamingParts.All(File =>
				                                GeneratedFolder.Equals(Path.GetFileName(Path.GetDirectoryName(File)), StringComparison.InvariantCultureIgnoreCase));

			if (AreStreamingPartsCorrect)
			{
				ReportInfo($"The streaming parts of the map are in the _Generated_ folder: {GetFileNames(StreamingParts)}");
			}

			return AreStreamingPartsCorrect;
		}

		// A map that is not World Partition has no streaming parts, so any other umap file is an unrequested package
		private bool AreNoOtherMapPackagesCooked(List<string> CookedPackageFiles)
		{
			string[] OtherMapPackageFiles = FindOtherMapPackageFiles(CookedPackageFiles);

			if (OtherMapPackageFiles.Any())
			{
				ReportError($"Packages other than the target map are cooked: {GetFileNames(OtherMapPackageFiles)}");
				CompleteTest(TestResult.Failed);
				return false;
			}

			return true;
		}

		private bool IsTargetMap(string CookedPackageFile)
		{
			return Path.GetFileName(CookedPackageFile).Equals(Map + MapExtension, StringComparison.OrdinalIgnoreCase);
		}

		private string[] FindOtherMapPackageFiles(List<string> CookedPackageFiles)
		{
			return CookedPackageFiles
				.Where(File => File.EndsWith(MapExtension, StringComparison.OrdinalIgnoreCase) && !IsTargetMap(File))
				.ToArray();
		}

		private static string GetFileNames(string[] Files)
		{
			return $"\n{string.Join("\n", Files.Select(Path.GetFileName))}";
		}
	}
}
