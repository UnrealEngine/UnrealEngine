// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Linq;
using Gauntlet;

namespace UE
{
	public class CookSinglePackageByTheBook : CookByTheBookEditor
	{
		private const string GeneratedFolder = "_Generated_";
		private readonly string Map;
		private readonly bool IsWorldPartitionMap;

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

			string SavedCookedPlatformPath = GetSavedCookedPlatformPath();

			bool bIsSinglePackageCorrect = IsSinglePackageCorrect(SavedCookedPlatformPath);

			return IsWorldPartitionMap
				? bIsSinglePackageCorrect && AreStreamingPartsCorrect(SavedCookedPlatformPath)
				: bIsSinglePackageCorrect && AreNoOtherMapPackagesCooked(SavedCookedPlatformPath);
		}

		private bool IsSinglePackageCorrect(string SavedCookedPlatformPath)
		{
			FileInfo[] MapFiles = DirectoryUtils
				.FindMatchingFiles(SavedCookedPlatformPath, @$"^{Map}\.(uexp|umap)$", -1)
				.ToArray(); // <Map>.uexp or <Map>.umap
			FileInfo[] AssetFiles = DirectoryUtils
				.FindMatchingFiles(SavedCookedPlatformPath, @"^.*\.uasset$", -1)
				.ToArray(); // any uasset files

			bool IsSinglePackageCorrect = MapFiles.Length == 2 && !AssetFiles.Any();

			if (IsSinglePackageCorrect)
			{
				ReportInfo($"The target package is cooked and correct: {GetFileNames(MapFiles)}");
			}

			return IsSinglePackageCorrect;
		}

		private bool AreStreamingPartsCorrect(string SavedCookedPlatformPath)
		{
			FileInfo[] StreamingParts = FindOtherMapPackageFiles(SavedCookedPlatformPath);

			bool AreStreamingPartsCorrect = StreamingParts.Any() &&
			                                StreamingParts.All(F =>
				                                GeneratedFolder.Equals(F.Directory?.Name, StringComparison.InvariantCultureIgnoreCase));

			if (AreStreamingPartsCorrect)
			{
				ReportInfo($"The streaming parts of the map are in the _Generated_ folder: {GetFileNames(StreamingParts)}");
			}

			return AreStreamingPartsCorrect;
		}

		// A map that is not World Partition has no streaming parts, so any other uexp or umap file is an unrequested package
		private bool AreNoOtherMapPackagesCooked(string SavedCookedPlatformPath)
		{
			FileInfo[] OtherMapPackageFiles = FindOtherMapPackageFiles(SavedCookedPlatformPath);

			if (OtherMapPackageFiles.Any())
			{
				ReportError($"Packages other than the target map are cooked: {GetFileNames(OtherMapPackageFiles)}");
				CompleteTest(TestResult.Failed);
				return false;
			}

			return true;
		}

		private FileInfo[] FindOtherMapPackageFiles(string SavedCookedPlatformPath)
		{
			return DirectoryUtils
				.FindMatchingFiles(SavedCookedPlatformPath, @$"^(?!{Map}\.(uexp|umap)$).*\.(uexp|umap)$", -1)
				.ToArray(); // any uexp or umap files except the <Map>
		}

		private static string GetFileNames(FileInfo[] Files)
		{
			return $"\n{string.Join("\n", Files.Select(F => F.Name))}";
		}
	}
}
