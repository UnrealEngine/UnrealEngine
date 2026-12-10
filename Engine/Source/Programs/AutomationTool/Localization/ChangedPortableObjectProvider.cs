// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;

namespace EpicGames.Localization
{
	/// <summary>
	/// Optional capability for a <see cref="LocalizationProvider"/> that can report which translations have moved
	/// since we last took them, letting the pipeline skip the import of a project where nothing did.
	/// Providers that cannot answer simply do not implement this, and the pipeline downloads everything as before.
	/// </summary>
	public interface IChangedPortableObjectProvider
	{
		/// <summary>
		/// Works out which of a project's portable object files have translations newer than the ones we already hold.
		/// Anything an implementation is unsure about must be reported as newer: a wrong "unchanged" silently drops a
		/// translation, where a wrong "changed" only costs time.
		/// </summary>
		/// <param name="ProjectName">Localization target being queried, for logging.</param>
		/// <param name="ProjectImportExportInfo">Describes the cultures, platforms and file layout to consider.</param>
		/// <param name="DownloadedUpToUtc">
		/// When every file of this target was last downloaded with no failure, as recorded by the download step rather
		/// than inferred from when its files were committed; anything published since is newer. Null when that is
		/// undefined, in which case a provider that judges changes by this time must report every file.
		/// </param>
		/// <returns>
		/// Absolute local portable object file paths with newer translations, or null if the provider could
		/// not answer - in which case the caller must download and import everything.
		/// </returns>
		Task<HashSet<string>> GetPortableObjectFilesWithNewerTranslationsAsync(
			string ProjectName,
			ProjectImportExportInfo ProjectImportExportInfo,
			DateTime? DownloadedUpToUtc);
	}
}
