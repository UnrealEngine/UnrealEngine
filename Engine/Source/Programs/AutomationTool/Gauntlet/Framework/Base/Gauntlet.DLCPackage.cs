// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using AutomationTool;
using EpicGames.Core;

namespace Gauntlet
{   
	/// <summary>
	/// Class mapping to a additional DLC build package
	/// </summary>
	public class DLCPackage
	{
		public string Name { get; }

		public FileReference Location { get; }

		public DLCPackage(string Name, FileReference Location)
		{
			this.Name = Name;
			this.Location = Location;
		}

		public override string ToString()
		{
			return Location == null ? Name : string.Format("{0} ({1})", Name, Location.GetFileName());
		}
	}

	/// <summary>
	/// Thrown when the requested DLC can't be resolved from the build
	/// </summary>
	public class DLCRequestException : AutomationException
	{
		public DLCRequestException(string Format, params object[] Args)
			: base(Format, Args)
		{
		}
	}

	/// <summary>
	/// Class to manage the retreiving DLC package information for an associated IBuild
	/// </summary>
	public static class DLCRequest
	{
		public const string RequestAllDLC = "all";

		/// <summary>
		/// Whether only the requested DLC should be installed, onto an application already installed on the device
		/// </summary>
		public static bool InstallOnlyDLC => Globals.Params.ParseParam("InstallDLCOnly");

		/// <summary>
		/// Find all the DLC packages from the provided IBuild
		/// </summary>
		public static List<DLCPackage> Resolve(IBuild Build)
		{
			List<string> RequestedNames = Globals.Params.ParseValues("InstallDLC", true);

			if (!RequestedNames.Any())
			{
				return new List<DLCPackage>();
			}

			if (!(Build is IBuildWithDLC BuildWithDLC))
			{
				if (RequestedNames.All(IsRequestForAll))
				{
					Log.Info("All DLC was requested but {BuildType} builds on {Platform} do not support DLC discovery, installing no DLC", Build.GetType().Name, Build.Platform);
					return new List<DLCPackage>();
				}

				throw new DLCRequestException("DLC install was requested ({0}) but {1} builds on {2} do not support DLC discovery.",
					string.Join(", ", RequestedNames), Build.GetType().Name, Build.Platform);
			}

			IReadOnlyList<DLCPackage> Available = BuildWithDLC.AvailableDLC;
			string AvailableNames = Available.Any() ? string.Join(", ", Available.Select(P => P.Name)) : "(none)";
			List<DLCPackage> Selected = new List<DLCPackage>();

			if (RequestedNames.Any(IsRequestForAll))
			{
				if (!Available.Any())
				{
					Log.Info("All DLC was requested but no DLC was discovered in {Build}, installing no DLC", Build.ToString());
				}

				List<IGrouping<string, DLCPackage>> Duplicates = Available
					.GroupBy(P => P.Name, StringComparer.OrdinalIgnoreCase)
					.Where(Group => Group.Count() > 1)
					.ToList();

				if (Duplicates.Any())
				{
					throw new DLCRequestException("All DLC was requested but multiple packages in {0} share a name: {1}.",
						Build.ToString(),
						string.Join("; ", Duplicates.Select(Group => string.Format("{0} ({1})", Group.Key, string.Join(", ", Group.Select(P => P.Location))))));
				}

				Selected.AddRange(Available);
			}

			foreach (string Name in RequestedNames.Where(Name => !IsRequestForAll(Name)))
			{
				List<DLCPackage> Matches = Available.Where(P => P.Name.Equals(Name, StringComparison.OrdinalIgnoreCase)).ToList();

				if (!Matches.Any())
				{
					throw new DLCRequestException("Requested DLC '{0}' was not found in {1}. Discovered DLC: {2}.",
						Name, Build.ToString(), AvailableNames);
				}

				if (Matches.Count > 1)
				{
					throw new DLCRequestException("Requested DLC '{0}' is ambiguous in {1}. {2} packages share that name: {3}.",
						Name, Build.ToString(), Matches.Count, string.Join(", ", Matches.Select(P => P.Location)));
				}

				DLCPackage Match = Matches.First();

				if (!Selected.Contains(Match))
				{
					Selected.Add(Match);
				}
			}

			return Selected;
		}

		/// <summary>
		/// Whether the requested name is the reserved value asking for every DLC found in the build
		/// </summary>
		private static bool IsRequestForAll(string Name)
		{
			return Name.Equals(RequestAllDLC, StringComparison.OrdinalIgnoreCase);
		}
	}
}
