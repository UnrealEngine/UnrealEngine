// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// On-disk layout of a journey's data folder (D-A-17), under the plugin's durable data directory:
/// <c>journeys/&lt;journeyId&gt;/</c> holding the run record (<c>journey.json</c>), the journey's copy of the
/// travel-package data (<c>travel-package.json</c>), the streamed output log, and the deploy leg's boarding-pass ticket.
/// </summary>
static class JourneyPaths
{
	/// <summary>The root holding every journey's data folder: <c>&lt;dataDir&gt;/journeys/</c> (D-A-17).</summary>
	public static DirectoryReference JourneysRoot(IAppDirectories<UnrealOnboardPlugin> appDirectories)
		=> DirectoryReference.Combine(appDirectories.GetDataDirectory(), "journeys");

	public static DirectoryReference JourneyDir(IAppDirectories<UnrealOnboardPlugin> appDirectories, string journeyId)
	{
		if (string.IsNullOrWhiteSpace(journeyId)
			|| journeyId is "." or ".."
			|| (journeyId.Length >= 2 && journeyId[1] == ':')
			|| journeyId.Contains('/', StringComparison.Ordinal)
			|| journeyId.Contains('\\', StringComparison.Ordinal)
			|| journeyId.EndsWith(".", StringComparison.Ordinal)
			|| journeyId.EndsWith(" ", StringComparison.Ordinal)
			|| journeyId.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
		{
			throw new ArgumentException("Journey id must be a single safe directory name.", nameof(journeyId));
		}
		return DirectoryReference.Combine(JourneysRoot(appDirectories), journeyId);
	}

	/// <summary>The deploy ticket: the resolved boarding pass JSON, copied in and passed to deploy.exe as --ticket.</summary>
	public static FileReference Ticket(DirectoryReference journeyDir) => FileReference.Combine(journeyDir, "boarding-pass.json");

	/// <summary>The travel-package file: the resolved package's catalog data (boarding-pass-format JSON), copied in at
	/// journey creation and parsed on open with the same parser the catalog uses — the folder's self-contained record of
	/// the package that seeded the journey. Distinct from the deploy <see cref="Ticket"/>, which the deploy leg stages.</summary>
	public static FileReference TravelPackage(DirectoryReference journeyDir) => FileReference.Combine(journeyDir, "travel-package.json");

	/// <summary>The journey's streamed output, one JSON-encoded <c>OutputLine</c> per line.</summary>
	public static FileReference OutputLog(DirectoryReference journeyDir) => FileReference.Combine(journeyDir, "output.log");

	/// <summary>The run record: metadata (id, display name, times, status) and the journey's flight-plan context.</summary>
	public static FileReference Record(DirectoryReference journeyDir) => FileReference.Combine(journeyDir, "journey.json");
}
