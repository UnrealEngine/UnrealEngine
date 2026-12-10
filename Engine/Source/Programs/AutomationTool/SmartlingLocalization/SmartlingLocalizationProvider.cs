// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using System;
using System.Diagnostics;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using AutomationTool;
using EpicGames.Localization;
using System.Threading;
using Microsoft.Extensions.Logging;

using static AutomationTool.CommandUtils;
using System.Linq;

#pragma warning disable SYSLIB0014

namespace EpicGames.SmartlingLocalization
{
	public class SmartlingConfig
	{
		public string ProjectId;
		public string UserId;
		public string UserSecret;
	}

	// A series of model classes to make deserialization of HTTP responses cleaner and easier 
	public class SmartlingResponseEnvelope<T>
	{
		public T Response { get; set; }
	}

	public class SmartlingDataEnvelope<T>
	{
		public T Data { get; set; }
	}

	public class SmartlingAuthenticationToken
	{
		public string AccessToken { get; set; }
		public int ExpiresIn { get; set; }
		public int RefreshExpiresIn { get; set; }
		public string RefreshToken { get; set; }
		public string TokenType { get; set; }
		public DateTime LastSuccessfulUpdateTime { get; set; }
	}

	public class SmartlingRequestError
	{
		public string Key { get; set; }
		public string Message { get; set; }
		
		public override string ToString()
		{
			return $"Key: {Key}\nMessage: {Message}";
		}
	}

	public class SmartlingRequestErrorsEnvelope
	{
		public List<SmartlingRequestError> Errors { get; set; }
	}

	// A single entry from the project's file/list response. Only FileUri is needed to know a file exists.
	public class SmartlingFileListItem
	{
		public string FileUri { get; set; }
	}

	// The "data" payload of GET
	public class SmartlingFileList
	{
		public int TotalCount { get; set; }
		public List<SmartlingFileListItem> Items { get; set; }
	}

	public abstract class SmartlingLocalizationProvider : LocalizationProvider, IChangedPortableObjectProvider
	{
		public SmartlingLocalizationProvider(LocalizationProviderArgs InArgs)
			: base(InArgs)
		{
			if (String.IsNullOrEmpty(LocalizationBranchName))
			{
				Logger.LogWarning("LocalizationBranchName is null or empty. The branch name is used to create the correct file URIs for Smartling. Wrong files may be downloaded from Smartling and files may be clobbered in Smartling. Please append a value to LocalizationName as a command line argument to fix this.");
			}
			Config = new SmartlingConfig();
			Client = new HttpClient() { Timeout = TimeSpan.FromSeconds(1300) };
			JsonOptions = new JsonSerializerOptions();
			JsonOptions.PropertyNameCaseInsensitive = true;
			JsonOptions.DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull;
			AuthenticationToken = null;
		}

		// public override Task InitializeProjectWithLocalizationProvider(string ProjectName, ProjectImportExportInfo ProjectImportInfo)
		// {
		// 	// @TODOLocalization: Throw an exception if the config data is null/invalid 
		// }

		// Returns Smartling file URIs, fetching it once per Smartling project and caching it for the lifetime of the process.
		private async Task<HashSet<string>> GetOrFetchExistingSmartlingFileUris(List<string> Logs)
		{
			string ProjectId = Config.ProjectId;
			await ExistingFileUrisSemaphore.WaitAsync();
			try
			{
				if (CachedExistingFileUrisByProject.TryGetValue(ProjectId, out HashSet<string> Cached))
				{
					Logs.Add($"Using cached Smartling file list ({Cached?.Count ?? 0} files) for project '{ProjectId}'.");
					return Cached;
				}

				HashSet<string> Result = await GetExistingSmartlingFileUris(Logs);
				// Only cache a successful lookup.
				if (Result != null)
				{
					CachedExistingFileUrisByProject[ProjectId] = Result;
				}
				return Result;
			}
			finally
			{
				ExistingFileUrisSemaphore.Release();
			}
		}

		// Queries Smartling for the set of file URIs that currently exist in the project, so the download step can
		// skip files that have never been uploaded (each of which would otherwise cost a failed download round-trip
		// per culture).
		// Note: this only proves the file exists in the project, not that a given locale has published translations
		// yet - that finer-grained check would require a per-file file/status query.
		private async Task<HashSet<string>> GetExistingSmartlingFileUris(List<string> Logs)
		{
			var ExistingFileUris = new HashSet<string>(StringComparer.Ordinal);

			string FileListEndpoint = $"https://api.smartling.com/files-api/v2/projects/{Config.ProjectId}/files/list";
			// The endpoint is paginated and Smartling caps the page size at 100. Page through until we've seen everything.
			const int PageSize = 100;
			int Offset = 0;
			int MaxTries = 5;

			while (true)
			{
				var FileListUriBuilder = new UriBuilder(FileListEndpoint) { Query = $"limit={PageSize}&offset={Offset}" };

				HttpResponseMessage FileListResponse = null;
				int CurrentTries = 1;
				while (true)
				{
					await GetAuthenticationToken(Logs);
					try
					{
						FileListResponse = await Client.GetAsync(FileListUriBuilder.Uri);
						if (FileListResponse.StatusCode == HttpStatusCode.Unauthorized)
						{
							++CurrentTries;
							if (CurrentTries > MaxTries)
							{
								Logs.Add($"[WARNING] Failed to list Smartling files (offset {Offset}). Exhausted all retries. Downloads will not be pre-filtered.");
								return null;
							}
							Logs.Add($"Encountered HTTP Status Code 401 listing Smartling files. Retrying {CurrentTries}/{MaxTries} times with refreshed authentication token.");
							continue;
						}
						break;
					}
					catch (Exception Ex)
					{
						++CurrentTries;
						if (CurrentTries > MaxTries)
						{
							Logs.Add($"[WARNING] Failed to list Smartling files (offset {Offset}) - {Ex}. Downloads will not be pre-filtered.");
							return null;
						}
						Logs.Add($"Failed to get Smartling file list response. Retrying {CurrentTries}/{MaxTries} times.");
					}
				}

				if (!FileListResponse.IsSuccessStatusCode)
				{
					Logs.Add($"[WARNING] Failed to list Smartling files (offset {Offset}). HTTP {(int)FileListResponse.StatusCode}. Downloads will not be pre-filtered.");
					await AppendRequestErrorsToLog(FileListResponse, Logs);
					return null;
				}

				string FileListResponseString = await FileListResponse.Content.ReadAsStringAsync();
				SmartlingFileList FileList = null;
				try
				{
					var FileListEnvelope = JsonSerializer.Deserialize<SmartlingResponseEnvelope<SmartlingDataEnvelope<SmartlingFileList>>>(FileListResponseString, JsonOptions);
					FileList = FileListEnvelope?.Response?.Data;
				}
				catch (JsonException Ex)
				{
					Logs.Add($"[WARNING] Could not parse Smartling file list response - {Ex.Message}. Downloads will not be pre-filtered.");
					return null;
				}

				if (FileList?.Items == null || FileList.Items.Count == 0)
				{
					// A 2xx response with no (further) items means we've collected everything that exists.
					break;
				}

				foreach (SmartlingFileListItem Item in FileList.Items)
				{
					if (Item?.FileUri != null)
					{
						ExistingFileUris.Add(Item.FileUri);
					}
				}

				Offset += FileList.Items.Count;
				// Stop once we've paged through everything the server reported, or a short page signals the end.
				if (FileList.Items.Count < PageSize || Offset >= FileList.TotalCount)
				{
					break;
				}
			}

			Logs.Add($"Found {ExistingFileUris.Count} existing file(s) in Smartling project '{Config.ProjectId}'.");
			return ExistingFileUris;
		}

		/// <inheritdoc/>
		/// <remarks>
		/// Smartling cannot yet report which translations changed: its recently-published list leaves out any file that
		/// still has strings in progress, and a file's last-modified time does not move when strings are published.
		/// Until it can, each file is downloaded here and compared with the one we hold, and the download step does not
		/// fetch it again. That saves importing an unchanged project, but not the download itself.
		/// </remarks>
		public async Task<HashSet<string>> GetPortableObjectFilesWithNewerTranslationsAsync(
			string ProjectName,
			ProjectImportExportInfo ProjectImportExportInfo,
			DateTime? DownloadedUpToUtc)
		{
			Logger.LogInformation($"Starting Smartling download for {ProjectName} project files, to compare them with the ones we hold.");
			Stopwatch Watch = Stopwatch.StartNew();

			var FilesWithNewerTranslations = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			(string POFilePath, DownloadOutcome Outcome)[] Downloads = await DownloadAllPOFiles(ProjectImportExportInfo);
			foreach ((string POFilePath, DownloadOutcome Outcome) in Downloads)
			{
				// A failed file is left for the download step to try again, and counts as newer as we cannot tell
				if (Outcome == DownloadOutcome.Failed)
				{
					FilesWithNewerTranslations.Add(POFilePath);
					continue;
				}

				CheckedDownloadOutcomes[POFilePath] = Outcome;
				if (Outcome == DownloadOutcome.Changed)
				{
					FilesWithNewerTranslations.Add(POFilePath);
				}
			}

			Watch.Stop();
			Logger.LogInformation($"Completed Smartling download for {ProjectName} project files in {Watch.ElapsedMilliseconds / 1000.0:F2} seconds. {FilesWithNewerTranslations.Count} of {Downloads.Length} differ from the ones we held.");
			return FilesWithNewerTranslations;
		}

		/// <summary>Writes buffered log lines out, honouring the [WARNING] and [FAILED] prefixes used throughout.</summary>
		private void FlushLogs(List<string> Logs)
		{
			lock (LoggerLock)
			{
				foreach (string Log in Logs)
				{
					if (Log.StartsWith("[WARNING]"))
					{
						Logger.LogWarning(Log);
					}
					else if (Log.StartsWith("[FAILED]"))
					{
						Logger.LogError(Log);
					}
					else
					{
						Logger.LogInformation(Log);
					}
				}
			}
		}

		public async override Task DownloadProjectFromLocalizationProvider(string ProjectName, ProjectImportExportInfo ProjectImportInfo)
		{
			await DownloadProjectWithResultAsync(ProjectName, ProjectImportInfo);
		}

		/// <inheritdoc/>
		public async override Task<LocalizationTransferResult> DownloadProjectWithResultAsync(string ProjectName, ProjectImportExportInfo ProjectImportInfo)
		{
			Logger.LogInformation($"Starting Smartling download for {ProjectName} project files.");
			Stopwatch Watch = Stopwatch.StartNew();
			(string POFilePath, DownloadOutcome Outcome)[] Downloads = await DownloadAllPOFiles(ProjectImportInfo);
			Watch.Stop();
			Logger.LogInformation($"Completed Smartling download for {ProjectName} project files in {Watch.ElapsedMilliseconds / 1000.0:F2} seconds.");

			return new LocalizationTransferResult(
				Downloads.Any(Download => Download.Outcome == DownloadOutcome.Failed),
				Downloads.Any(Download => Download.Outcome == DownloadOutcome.Changed));
		}

		/// <summary>What a single translated file's download came to.</summary>
		private enum DownloadOutcome
		{
			NotInSmartling,
			Failed,
			Unchanged,
			Changed,
		}

		/// <summary>What a single source file's upload came to.</summary>
		private enum UploadOutcome
		{
			NotUploaded,
			Failed,
			Uploaded,
		}

		/// <summary>Downloads every translated file of the project, reporting what became of each one.</summary>
		private async Task<(string POFilePath, DownloadOutcome Outcome)[]> DownloadAllPOFiles(ProjectImportExportInfo ProjectImportInfo)
		{
			// Find out which files actually exist in Smartling up front so we can skip downloads for files that were never uploaded
			List<string> PreflightLogs = new List<string>();
			HashSet<string> ExistingFileUris = await GetOrFetchExistingSmartlingFileUris(PreflightLogs);
			FlushLogs(PreflightLogs);

			var DownloadTasks = new List<Task<(string POFilePath, DownloadOutcome Outcome)>>();
			// Get the latest files for each culture.
			foreach (var Culture in ProjectImportInfo.CulturesToGenerate)
			{
				// Skip the native culture as we don't need the original source from Smartling
				if (Culture == ProjectImportInfo.NativeCulture)
				{
					continue;
				}

				DownloadTasks.Add(DownloadLatestPOFileAndLog(Culture, null, ProjectImportInfo, ExistingFileUris));
				foreach (var Platform in ProjectImportInfo.SplitPlatformNames)
				{
					DownloadTasks.Add(DownloadLatestPOFileAndLog(Culture, Platform, ProjectImportInfo, ExistingFileUris));
				}
			}
			return await Task.WhenAll(DownloadTasks);
		}

		private async Task<(string POFilePath, DownloadOutcome Outcome)> DownloadLatestPOFileAndLog(string EpicLocale, string Platform, ProjectImportExportInfo ProjectImportInfo, HashSet<string> ExistingFileUris)
		{
			(List<string> Logs, string POFilePath, DownloadOutcome Outcome) = await DownloadLatestPOFile(EpicLocale, Platform, ProjectImportInfo, ExistingFileUris);
			FlushLogs(Logs);
			return (POFilePath, Outcome);
		}

		/// <summary>
		/// Hash of what a PO file says rather than how it is laid out, or null if it does not exist or cannot be read. The header is
		/// skipped as it holds timestamps, and a string wrapped over several lines hashes the same as one written on a
		/// single line, as Smartling wraps long strings where our own export does not.
		/// </summary>
		private static byte[] HashPortableObjectContent(FileInfo POFile)
		{
			POFile.Refresh();
			if (!POFile.Exists)
			{
				return null;
			}

			// Streamed a logical line at a time, as a PO file can run to hundreds of megabytes and every culture is
			// downloaded at once
			using IncrementalHash Hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
			var LogicalLine = new StringBuilder();
			bool bHasLogicalLine = false;

			void AddLine(string Line)
			{
				// A line holding only a quoted string continues the string on the line before it
				string TrimmedLine = Line.Trim();
				bool bContinuesString = bHasLogicalLine && TrimmedLine.Length >= 2 && TrimmedLine.StartsWith('"') && TrimmedLine.EndsWith('"')
					&& LogicalLine.Length > 0 && LogicalLine[LogicalLine.Length - 1] == '"';
				if (bContinuesString)
				{
					LogicalLine.Length -= 1;
					LogicalLine.Append(TrimmedLine, 1, TrimmedLine.Length - 1);
					return;
				}

				if (bHasLogicalLine)
				{
					Hash.AppendData(Encoding.UTF8.GetBytes(LogicalLine.Append('\n').ToString()));
				}
				LogicalLine.Clear().Append(Line);
				bHasLogicalLine = true;
			}

			// The first entry is held back until we know whether it is the header, which is left out
			var FirstEntry = new List<string>();
			bool bIsInFirstEntry = true;
			try
			{
				foreach (string Line in File.ReadLines(POFile.FullName))
				{
					if (bIsInFirstEntry)
					{
						if (Line.Length > 0)
						{
							FirstEntry.Add(Line);
							continue;
						}

						bIsInFirstEntry = false;
						if (IsPortableObjectHeader(FirstEntry))
						{
							continue;
						}
						FirstEntry.ForEach(AddLine);
					}

					AddLine(Line);
				}
			}
			catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException)
			{
				return null;
			}

			if (bIsInFirstEntry && !IsPortableObjectHeader(FirstEntry))
			{
				FirstEntry.ForEach(AddLine);
			}
			if (bHasLogicalLine)
			{
				Hash.AppendData(Encoding.UTF8.GetBytes(LogicalLine.Append('\n').ToString()));
			}
			return Hash.GetHashAndReset();
		}

		/// <summary>Whether a PO entry is the header: the one with an empty msgid and no context.</summary>
		private static bool IsPortableObjectHeader(List<string> EntryLines)
		{
			int MsgIdIndex = EntryLines.FindIndex(Line => Line.StartsWith("msgid "));
			if (MsgIdIndex < 0 || EntryLines.Any(Line => Line.StartsWith("msgctxt")))
			{
				return false;
			}

			// A msgid written as "" and continued on the following lines is not empty
			bool bIsEmptyMsgId = EntryLines[MsgIdIndex].Trim() == "msgid \"\"";
			bool bIsContinued = MsgIdIndex + 1 < EntryLines.Count && EntryLines[MsgIdIndex + 1].TrimStart().StartsWith('"');
			return bIsEmptyMsgId && !bIsContinued;
		}

		private async Task<(List<string> Logs, string POFilePath, DownloadOutcome Outcome)> DownloadLatestPOFile(string EpicLocale, string Platform, ProjectImportExportInfo ProjectImportInfo, HashSet<string> ExistingFileUris)
		{
			List<string> Logs = new List<string>();
			await GetAuthenticationToken(Logs);

			var DestinationDirectory = String.IsNullOrEmpty(Platform)
			? new DirectoryInfo(CommandUtils.CombinePaths(RootWorkingDirectory, ProjectImportInfo.DestinationPath))
			: new DirectoryInfo(CommandUtils.CombinePaths(RootWorkingDirectory, ProjectImportInfo.DestinationPath, ProjectImportExportInfo.PlatformLocalizationFolderName, Platform));
			var CultureDirectory = (ProjectImportInfo.bUseCultureDirectory) ? new DirectoryInfo(Path.Combine(DestinationDirectory.FullName, EpicLocale)) : DestinationDirectory;

			var ExportFile = new FileInfo(Path.Combine(CultureDirectory.FullName, ProjectImportInfo.PortableObjectName));
			string POFilePath = Path.GetFullPath(ExportFile.FullName);
			// note that the Smartling Filename and Uri may be different
			var SmartlingFilename = GetSmartlingFilename(ProjectImportInfo.PortableObjectName, Platform);
			// The file URI is locale-independent (the locale lives in the request path, not the URI), so a single
			// project-wide file list is enough to tell whether this file exists at all in Smartling.
			string SmartlingFileUri = GetSmartlingFileUri(SmartlingFilename);

			// If we have an authoritative list of existing files and this one isn't in it, it was never uploaded.
			// Skip it rather than spending a download round-trip that we know will fail. A null set means the
			// pre-flight lookup failed, so we don't filter and fall back to attempting the download.
			if (ExistingFileUris != null && !ExistingFileUris.Contains(SmartlingFileUri))
			{
				Logs.Add($"Skipping download of '{SmartlingFileUri}' ({EpicLocale}). File is not present in Smartling (it may need to be uploaded first).");
				return (Logs, POFilePath, DownloadOutcome.NotInSmartling);
			}

			if (CheckedDownloadOutcomes.TryGetValue(POFilePath, out DownloadOutcome CheckedOutcome))
			{
				Logs.Add($"Skipping download of '{SmartlingFileUri}' ({EpicLocale}). The changed-PO check already downloaded it.");
				return (Logs, POFilePath, CheckedOutcome);
			}

			Logs.Add($"Downloading: '{SmartlingFilename}' as '{ExportFile.FullName}' ({EpicLocale})");

			string SmartlingLocale = ConvertEpicLocaleToSmartlingLocale(EpicLocale);
			string DownloadEndpoint = $"https://api.smartling.com/files-api/v2/projects/{Config.ProjectId}/locales/{SmartlingLocale}/file";
			var DownloadUriBuilder = new UriBuilder(DownloadEndpoint);
			// Changing the retrieval type to pseudo is a good way to test downloads
			// Published here doesn't necessarily mean that the strings are done translating. The Smartling configuration allows publishing every step of the way in the pipeline. We are just approximating "pending" by leveraging the Smartling workflow istead of the API.
			string DownloadRetrievalType = "published";
			string DownloadQueryString = $"fileUri={SmartlingFileUri}&retrievalType={DownloadRetrievalType}&includeOriginalStrings=false";
			DownloadUriBuilder.Query = DownloadQueryString;

			HttpResponseMessage DownloadResponse = null;
			int MaxTries = 5;
			// 1 to account for the initial try 
			int CurrentTries = 1;
			// The base for which all the exponential back off will be derived from.
			int InitialTimeOut = 250;
			int CurrentTimeOut = CurrentTries * InitialTimeOut;
			// Measures how long it takes from sending a response to successfully getting a response 
			Stopwatch DownloadStopWatch = new Stopwatch();
			while (true)
			{
				CurrentTimeOut = CurrentTries * InitialTimeOut;
				Logs.Add($"Current time out for download response {CurrentTimeOut}s.");
				TimeSpan Timeout = TimeSpan.FromSeconds(CurrentTimeOut);
				using var CancellationToken = new CancellationTokenSource(Timeout);
				try
				{
					DownloadStopWatch.Start(); 
					DownloadResponse = await Client.GetAsync(DownloadUriBuilder.Uri, CancellationToken.Token);
					if (DownloadResponse.StatusCode == HttpStatusCode.Unauthorized)
					{
						++CurrentTries;
						if (CurrentTries > MaxTries)
						{
							DownloadStopWatch.Stop();
							Logs.Add($"[WARNING] Failed in downloading: '{ExportFile.FullName}' ({EpicLocale}) exhausted all retries after {DownloadStopWatch.ElapsedMilliseconds / 1000}.");
							return (Logs, POFilePath, DownloadOutcome.Failed);
						}
						Logs.Add($"Encountered HTTP Status Code 401. Authentication most likely expired. Retrying {CurrentTries}/{MaxTries} times with refreshed authentication token.");
						await GetAuthenticationToken(Logs);
						continue;
					}
					break;
				}
				catch (Exception Ex)
				{
					++CurrentTries;
					if (CurrentTries > MaxTries)
					{
						DownloadStopWatch.Stop();
						Logs.Add($"[WARNING] Failed in downloading: '{ExportFile.FullName}' ({EpicLocale}) exhausted all retries in {DownloadStopWatch.ElapsedMilliseconds / 1000.0:F2} seconds. - {Ex}");
						return (Logs, POFilePath, DownloadOutcome.Failed);
					}
					Logs.Add($"Failed to get download response. Retrying {CurrentTries}/{MaxTries} times.");
					// We need to retreive the authentication token again because after each timeout, we may exceed the validity of the authentication token 
					await GetAuthenticationToken(Logs);
				}
			}

			DownloadOutcome Outcome = DownloadOutcome.Failed;
			if (DownloadResponse.IsSuccessStatusCode)
			{
				byte[] HeldContentHash = HashPortableObjectContent(ExportFile);

				// A dry run downloads beside the file held rather than over it, and the import reads that _dryrun file in its place.
				// Compared with the file held all the same, so the import skip still has an answer.
				if (bIsRunningDryRun)
				{
					ExportFile = new FileInfo(LocalizationDryRun.GetDryRunPath(ExportFile.FullName));
				}

				if (!CultureDirectory.Exists)
				{
					Logger.LogInformation($"Culture directory for '{EpicLocale}' does not exist. Creating directory '{CultureDirectory.FullName}'");
					CultureDirectory.Create();
					CultureDirectory.Refresh();
				}
				// Do not initialize this to true. Further down we will do a check to see the previous state of the file and restore the read-only settings of the file.
				// Even if a file did not exist on disk yet and was downloaded by Smartling, fi this defaults to true, the file will be set to read-only
				// Newly downloaded files would be added by Perforce during commandlet execution. Files added by Perforce will NOT have their read-only status removed 
				// That only happens for perforce check outs. As such, adding a newly downloaded file that is read-only will cause commandlets that need to update the file to fail 
				bool ExportFileWasReadOnly = false;
				if (ExportFile.Exists)
				{
					// We're going to clobber the existing PO file, so make sure it's writable (it may be read-only if in Perforce)
					ExportFileWasReadOnly = ExportFile.IsReadOnly;
					ExportFile.IsReadOnly = false;
				}
				// Download the file 
				// Written beside the file and moved over it once complete, so a transfer that fails part way leaves the
				// file we held rather than a partial one
				string PartialDownloadPath = ExportFile.FullName + ".download";
				try
				{
					using (var DownloadStream = await DownloadResponse.Content.ReadAsStreamAsync())
					{
						using (var DownloadFileStream = new FileStream(PartialDownloadPath, FileMode.Create, FileAccess.Write))
						{
							await DownloadStream.CopyToAsync(DownloadFileStream);
						}
					}
					File.Move(PartialDownloadPath, ExportFile.FullName, true);
				}
				catch (Exception Ex)
				{
					// The file we held is untouched, so only this file failed, and the rest of the project still downloads
					DownloadStopWatch.Stop();
					if (ExportFileWasReadOnly)
					{
						ExportFile.IsReadOnly = true;
					}
					Logs.Add($"[FAILED] Downloading: '{ExportFile.FullName}' ({EpicLocale}) could not be written in {DownloadStopWatch.ElapsedMilliseconds / 1000.0:F2} seconds - {Ex.Message}");
					return (Logs, POFilePath, DownloadOutcome.Failed);
				}
				finally
				{
					if (File.Exists(PartialDownloadPath))
					{
						File.Delete(PartialDownloadPath);
					}
				}
				// We refresh to update the state of the ifle after it's downloaded 
				ExportFile.Refresh();
				DownloadStopWatch.Stop();
				// A file that cannot be read back, before or after, counts as changed, as we cannot tell
				byte[] DownloadedContentHash = HashPortableObjectContent(ExportFile);
				Outcome = HeldContentHash != null && DownloadedContentHash != null && HeldContentHash.SequenceEqual(DownloadedContentHash) ? DownloadOutcome.Unchanged : DownloadOutcome.Changed;
				Logs.Add($"[SUCCESS] Downloading: '{SmartlingFileUri}' as '{ExportFile.FullName}' ({EpicLocale}) size {ExportFile.Length / 1024.0:F2}kb in {DownloadStopWatch.ElapsedMilliseconds / 1000.0:F2} seconds.");
				// Reset the write status of the file
				if (ExportFileWasReadOnly)
				{
					ExportFile.IsReadOnly = true;
				}

				// Update the back-up copy so we can diff against what we got from Smartling, and what the gather commandlet produced
				// This can be used to verify if the Smartling download is corrupt or if our export file is corrupted.
				// Set the flag to true for debug. 
				bool bCreateBackupCopy = false;
				if (bCreateBackupCopy)
				{
					string ExportFileCopyPath = Path.Combine(ExportFile.DirectoryName, $"{Path.GetFileNameWithoutExtension(ExportFile.Name)}_FromSmartling{ExportFile.Extension}");
					Logs.Add($"Updating Smartling copy '{ExportFileCopyPath}'");
					var ExportFileCopy = new FileInfo(ExportFileCopyPath);

					var ExportFileCopyWasReadOnly = false;
					if (ExportFileCopy.Exists)
					{
						// We're going to clobber the existing PO file, so make sure it's writable (it may be read-only if in Perforce)
						ExportFileCopyWasReadOnly = ExportFileCopy.IsReadOnly;
						ExportFileCopy.IsReadOnly = false;
					}

					ExportFile.CopyTo(ExportFileCopy.FullName, true);
					// reset the read/write status 
					if (ExportFileCopyWasReadOnly)
					{
						ExportFileCopy.IsReadOnly = true;
					}
					// We don't upload the copy to p4 as it's no longer strictly necessary. Just use the file as a lcoal debug. 
				}
			}
			else
			{
				// The file may not currently exist in Smartling and will need to be uploaded first via the Upload step later on. 
				DownloadStopWatch.Stop();
				Logs.Add($"[FAILED] Downloading: '{ExportFile.FullName}' ({EpicLocale} in {DownloadStopWatch.ElapsedMilliseconds / 1000.0:F2} seconds. The file may need to be uploaded first.)");
				await AppendRequestErrorsToLog(DownloadResponse, Logs);
			}
			return (Logs, POFilePath, Outcome);
		}

		private async Task AppendRequestErrorsToLog(HttpResponseMessage Response, List<string> Logs)
		{
			foreach (string RequestError in await GetRequestErrors(Response))
			{
				Logs.Add($"Smartling Info:\n {RequestError}");
			}

		}

		// Parses the Smartling error envelope from a failed response into a list of formatted error strings
		private async Task<List<string>> GetRequestErrors(HttpResponseMessage Response)
		{
			string ResponseString = await Response.Content.ReadAsStringAsync();

			// A failed/malformed Smartling response may not deserialize
			SmartlingResponseEnvelope<SmartlingRequestErrorsEnvelope> ResponseEnvelope = null;
			try
			{
				ResponseEnvelope = JsonSerializer.Deserialize<SmartlingResponseEnvelope<SmartlingRequestErrorsEnvelope>>(ResponseString, JsonOptions);
			}
			catch (JsonException)
			{
				// Leave ResponseEnvelope null and fall through
			}

			List<SmartlingRequestError> Errors = ResponseEnvelope?.Response?.Errors;
			if (Errors == null)
			{
				return string.IsNullOrWhiteSpace(ResponseString)
					? new List<string>()
					: new List<string> { $"Unparseable Smartling error response: {ResponseString}" };
			}

			return Errors.Where(RequestError => RequestError != null).Select(RequestError => RequestError.ToString()).ToList();
		}

		public async override Task UploadProjectToLocalizationProvider(string ProjectName, ProjectImportExportInfo ProjectExportInfo)
		{
			await UploadProjectWithResultAsync(ProjectName, ProjectExportInfo);
		}

		/// <inheritdoc/>
		public async override Task<LocalizationTransferResult> UploadProjectWithResultAsync(string ProjectName, ProjectImportExportInfo ProjectExportInfo)
		{
			Logger.LogInformation($"Starting Smartling upload for {ProjectName} project files.");
			Stopwatch Watch = Stopwatch.StartNew();
			var UploadTasks = new List<Task<UploadOutcome>>();
			// Upload the .po file for the native culture first
			UploadTasks.Add(UploadLatestPOFileAndLog(ProjectExportInfo.NativeCulture, null, ProjectExportInfo));

			foreach (var Platform in ProjectExportInfo.SplitPlatformNames)
			{
				UploadTasks.Add(UploadLatestPOFileAndLog(ProjectExportInfo.NativeCulture, Platform, ProjectExportInfo));
			}
			UploadOutcome[] Uploads = await Task.WhenAll(UploadTasks);

			// Uploading all cultures is a legacy behavior from Onesky that isn't currently needed within our workflow. We can support this if there is a need. 
			Watch.Stop();
			Logger.LogInformation($"Completed Smartling upload for {ProjectName} project files in {Watch.ElapsedMilliseconds / 1000.0:F2} seconds.");

			return new LocalizationTransferResult(Uploads.Contains(UploadOutcome.Failed), Uploads.Contains(UploadOutcome.Uploaded));
		}

		private async Task<UploadOutcome> UploadLatestPOFileAndLog(string EpicLocale, string Platform, ProjectImportExportInfo ProjectExportInfo)
		{
			(List<string> Logs, UploadOutcome Outcome) = await UploadLatestPOFile(EpicLocale, Platform, ProjectExportInfo);
			FlushLogs(Logs);
			return Outcome;
		}

		// Determines whether a PO file contains any translatable source strings by counting "msgid" (necessarely appears once in the header)
		private static bool PortableObjectHasSourceStrings(FileInfo PortableObjectFile)
		{
			int MsgIdCount = 0;
			foreach (string Line in File.ReadLines(PortableObjectFile.FullName))
			{
				if (Line.StartsWith("msgid \"", StringComparison.Ordinal) && ++MsgIdCount > 1)
				{
					return true;
				}
			}
			return false;
		}

		private async Task<(List<string> Logs, UploadOutcome Outcome)> UploadLatestPOFile(string EpicLocale, string Platform, ProjectImportExportInfo ProjectExportInfo)
		{
			List<string> Logs = new List<string>();
			await GetAuthenticationToken(Logs);

			var SourceDirectory = String.IsNullOrEmpty(Platform)
				? new DirectoryInfo(CommandUtils.CombinePaths(RootWorkingDirectory, ProjectExportInfo.DestinationPath))
				: new DirectoryInfo(CommandUtils.CombinePaths(RootWorkingDirectory, ProjectExportInfo.DestinationPath, ProjectImportExportInfo.PlatformLocalizationFolderName, Platform));
			var CultureDirectory = (ProjectExportInfo.bUseCultureDirectory) ? new DirectoryInfo(Path.Combine(SourceDirectory.FullName, EpicLocale)) : SourceDirectory;
			string FileToUploadPath = Path.Combine(CultureDirectory.FullName, ProjectExportInfo.PortableObjectName);
			var FileToUpload = new FileInfo(FileToUploadPath);
			if (!FileToUpload.Exists)
			{
				// The export should have written it, so the project's sources did not all reach Smartling
				Logs.Add($"Unable to upload '{FileToUploadPath}'. File does not exist.");
				return (Logs, UploadOutcome.Failed);
			}
			// Skip PO files that contain no translatable source strings
			if (!PortableObjectHasSourceStrings(FileToUpload))
			{
				Logs.Add($"Skipping upload of '{FileToUploadPath}' ({EpicLocale}). The PO file is header-only and has no translatable source strings.");
				return (Logs, UploadOutcome.NotUploaded);
			}
			string SmartlingFilename = GetSmartlingFilename(ProjectExportInfo.PortableObjectName, Platform);
			string SmartlingFileUri = GetSmartlingFileUri(SmartlingFilename);
			bool bIsNative = EpicLocale == ProjectExportInfo.NativeCulture;

			Logs.Add($"Uploading: '{FileToUpload.FullName}' as '{SmartlingFileUri}' ({EpicLocale})");
			// For now we only upload the file in the native locale
			// It is dissuaded to import translations to Smartling. Perform all translations in the Smartling dashboard instead.

			string UploadEndpoint = $"https://api.smartling.com/files-api/v2/projects/{Config.ProjectId}/file";

			using var UploadMultipartFormDataContent = new MultipartFormDataContent();
				var UploadFileStreamContent = new StreamContent(File.OpenRead(FileToUpload.FullName));
			// generic binary stream we will simply consider the octet-stream mime type 
			UploadFileStreamContent.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
			UploadMultipartFormDataContent.Add(UploadFileStreamContent, "file", SmartlingFileUri);
			UploadMultipartFormDataContent.Add(new StringContent(SmartlingFileUri, Encoding.UTF8, "application/json"), "fileUri");
			UploadMultipartFormDataContent.Add(new StringContent("gettext", Encoding.UTF8, "application/json"), "fileType");
			// We introduce a Smartling namespace to leverage Smartling's string sharing feature
			// Following Smartling best practices, we make the Smartling namespace the same as the full file path of the file.
			// https://help.smartling.com/hc/en-us/articles/360008143833-String-Sharing-and-Namespaces-via-Smartling-API
			UploadMultipartFormDataContent.Add(new StringContent(SmartlingFilename, Encoding.UTF8, "application/json"), "smartling.namespace");
			// all placeholder values in the source files will raise warnings in Smartling which need to be manually reviewed.
			// This allows the warnings to be resolved. The regex designates anything within {} to be a placeholder value.
			// This accounts for the common FText formatted string placeholders of {0} or {MyPlaceholderVariable}
			UploadMultipartFormDataContent.Add(new StringContent("\\{([^}]+)\\}", Encoding.UTF8, "application/json"), "smartling.placeholder_format_custom");
			// Controls whether base characters ( > < & " ) are "escaped" into entities 
			// We set this as false so that we don't automatically escape and have Smartling think these are HTML tags or something.
			// https://help.smartling.com/hc/en-us/articles/360007894594-Gettext-PO-POT
			UploadMultipartFormDataContent.Add(new StringContent("false", Encoding.UTF8, "application/json"), "smartling.entity_escaping");

			HttpResponseMessage UploadResponse = null;
			int CurrentTries = 1;
			int MaxTries = 5;
			// @TODOLocalization: Doing retries with exponential backoff won't work great with uploads as we'll run into HTTP 402 errors where the resource is locked. Need to find a way around that.
			// For now, we don't run into issues of timing out or failure to authenticate, so we're fine. But this isn't correct  
			while (true)
			{
				try
				{
					UploadResponse = await Client.PostAsync(UploadEndpoint, UploadMultipartFormDataContent);
					if (UploadResponse.StatusCode == HttpStatusCode.Unauthorized)
					{
						++CurrentTries;
						if (CurrentTries > MaxTries)
						{
							Logs.Add($"[WARNING] Failed in uploading: '{FileToUpload.FullName}' ({EpicLocale}). Exhausted all retries.");
							return (Logs, UploadOutcome.Failed);
						}
						Logs.Add($"Encountered HTTP Status Code 401. Authentication token most likely expired. Retrying {CurrentTries}/{MaxTries} times with refreshed authentication token.");
						continue;
					}
					break;
				}
				catch (Exception Ex)
				{
					Logs.Add($"[WARNING] Failed in uploading: '{FileToUpload.FullName}' ({EpicLocale}) - {Ex}");
					return (Logs, UploadOutcome.Failed);
				}
			}

			UploadOutcome Outcome = UploadResponse.IsSuccessStatusCode ? UploadOutcome.Uploaded : UploadOutcome.Failed;
			if (UploadResponse.IsSuccessStatusCode)
			{
				Logs.Add($"[SUCCESS] Uploading: '{FileToUpload.FullName}' ({EpicLocale})");
			}
			else
			{
				// Fold the Smartling error details into the log line itself
				List<string> RequestErrors = await GetRequestErrors(UploadResponse);
				string ErrorDetail = RequestErrors.Count > 0 ? $" Smartling Info: {String.Join("; ", RequestErrors)}" : "";
				Logs.Add($"[FAILED] Failed in uploading: '{FileToUpload.FullName}' ({EpicLocale}).{ErrorDetail}");
			}
			return (Logs, Outcome);
		}

		// Override in child classes if there is a different set of languages that you need translations for 
		virtual protected Dictionary<string,string> GetEpicLocaleToSmartlingLocaleDictionary()
		{
			// Smartling mostly uses the same language codes as Unreal, however there are some differences
			// Login to the Smartling dashboard and check the languages you are translating to for each project. 
			return new Dictionary<string, string>
			{
				{ "es",  "es-ES" },	// Spain Spanish
				{ "es-419",  "es-MX" },	// Mexico Spanish
				{ "zh-Hans", "zh-CN" },	// Simp Chinese
				{ "zh-Hant", "zh-TW" },	// Trad Chinese
			};
		}

		private string ConvertEpicLocaleToSmartlingLocale(string EpicLocale)
		{
			string SmartlingLocale = null;
			var CultureMappings = GetEpicLocaleToSmartlingLocaleDictionary();
			if (CultureMappings.TryGetValue(EpicLocale, out SmartlingLocale))
			{
				return SmartlingLocale;
			}
			return EpicLocale;
		}

		private string GetSmartlingFilename(string BaseFilename, string Platform)
		{
			string SmartlingFilename = BaseFilename;
			if (!String.IsNullOrEmpty(Platform))
			{
				// Apply the platform suffix.
				string SmartlingFilenameWithSuffix = Path.GetFileNameWithoutExtension(SmartlingFilename) + "_" + Platform + Path.GetExtension(SmartlingFilename);
				SmartlingFilename = SmartlingFilenameWithSuffix;
			}
			if (!String.IsNullOrEmpty(RemoteFilenamePrefix))
			{
				// Apply the prefix (this is used to avoid collisions with plugins that use the same name for their PO files)
				// E.g Say you have both PluginA and PluginB with a loc target called Plugin. This would cause the remote names to be PluginA_Plugin and PluginB_Plugin rather than conflict.
				SmartlingFilename = RemoteFilenamePrefix + "_" + SmartlingFilename;
			}
			return SmartlingFilename;
		}

		private string GetSmartlingFileUri(string SmartlingFilename)
		{
			// The LocalizationBranchName variable is populated by the LocalizationBranch command line argument 
			// It needs to be valid to ensure that the correct file is interacted with on Smartling. 
			// We already raise a warning in the constructor, but we dont' crash as we don't want the automation jobs to end with localization
			if (!String.IsNullOrEmpty(LocalizationBranchName))
			{
				// Apply the localization branch suffix.
				string SmartlingFilenameWithSuffix = Path.GetFileNameWithoutExtension(SmartlingFilename) + "_" + LocalizationBranchName + Path.GetExtension(SmartlingFilename);
				return SmartlingFilenameWithSuffix;
			}
			return SmartlingFilename;
		}

		private async Task GetAuthenticationToken(List<string> Logs)
		{
			// If the token is still valid, we just return. Otherwise we either refresh or authenticate again.

		
			// Any retreival or modification of the authentication token must be protected by this semaphore
			// Calls to RequestAuthenticationToken() and RefreshAuthenticationToken() are also protected by this semaphore.
			//  Do not call RequestAuthenticationToken() or RefreshAuthenticationToken() by themselves as they are not thread safe.
			await AuthenticationTokenSemaphore.WaitAsync();
			try
			{
				// If the last successful update + time to expire is still less than our current time accounting for some slack, we don't need to do anything to the token.
				// We account for slack as it makes little sense to try authenticating with only 1s of validity left on a busy network
				int Slack = 30;
				if (AuthenticationToken != null && AuthenticationToken.LastSuccessfulUpdateTime.AddSeconds(AuthenticationToken.ExpiresIn - Slack) > DateTime.UtcNow)
				{
					Logs.Add("Authentication token still valid. Using current authentication token.");
					return;
				}

				if (AuthenticationToken != null && AuthenticationToken.LastSuccessfulUpdateTime.AddSeconds(AuthenticationToken.RefreshExpiresIn) > DateTime.UtcNow)
				{
					try
					{
						await RefreshAuthenticationToken(Logs);
					}
					catch (Exception)
					{
						await RequestAuthenticationToken(Logs);
					}
				}
				else
				{
					await RequestAuthenticationToken(Logs);
				}
			}
			finally
			{
				AuthenticationTokenSemaphore.Release();
			}
		}

		/// <summary>
		/// Requests a new authentication token from the Smartling endpoints. This call is not threadsafe and should ONLY be used from GetAuthenticationToken() where the AuthenticationToken instane is protected by syncrhonization primitives. Do not call this function directly.
		/// </summary>
		/// <param name="Logs"></param>
		/// <returns></returns>
		private async Task RequestAuthenticationToken(List<string> Logs)
		{
			string AuthenticateEndpoint = "https://api.smartling.com/auth-api/v2/authenticate";
			// serialize from Dictionary as MultipartFormDataContent not supported as a content-type 
			var AuthenticateRequestContent = new Dictionary<string, string>()
			{
				{ "userIdentifier", Config.UserId},
				{ "userSecret", Config.UserSecret}
			};
			var AuthenticateRequestContentJson = JsonSerializer.Serialize(AuthenticateRequestContent, JsonOptions);
			var AuthenticateRequestStringContent = new StringContent(AuthenticateRequestContentJson, Encoding.UTF8, "application/json");
			try
			{
				var AuthenticateResponse = Client.PostAsync(AuthenticateEndpoint, AuthenticateRequestStringContent).Result;
				if (AuthenticateResponse.IsSuccessStatusCode)
				{
					string AuthenticateResponseString = await AuthenticateResponse.Content.ReadAsStringAsync();
					var AuthenticateResponseEnvelope = JsonSerializer.Deserialize<SmartlingResponseEnvelope<SmartlingDataEnvelope<SmartlingAuthenticationToken>>>(AuthenticateResponseString, JsonOptions);
					AuthenticationToken = AuthenticateResponseEnvelope.Response.Data;
					AuthenticationToken.LastSuccessfulUpdateTime = DateTime.UtcNow;
					Client.DefaultRequestHeaders.Authorization = new AuthenticationHeaderValue(AuthenticationToken.TokenType, AuthenticationToken.AccessToken);
					Logs.Add("Successfully retrieved authentication token!");
				}
				else
				{
					Logs.Add("Failed to retrieve authentication token.");
					await AppendRequestErrorsToLog(AuthenticateResponse, Logs);
				}
			}
			catch (Exception Ex)
			{
				Logs.Add($"Failed to retrieve authentication token. {Ex}");
			}
		}

		/// <summary>
		/// Refreshes the authentication token using the Smarglin endpoint. This function is not thread safe and should ONLY be called by GetAuthenticationToken() where synchronization is used to protect the AuthenticationToken instance. Do not call this function directly, use GetAuthenticationToken() isntead.
		/// </summary>
		/// <param name="Logs"></param>
		/// <returns></returns>
		private async Task RefreshAuthenticationToken(List<string> Logs)
		{
			string RefreshEndpoint = "https://api.smartling.com/auth-api/v2/authenticate/refresh"; 
			// serialize from Dictionary as MultipartFormDataContent not supported as a content-type 
			var RefreshRequestContent = new Dictionary<string, string>()
			{
				{ "refreshToken", AuthenticationToken.RefreshToken}
			};
			var RefreshRequestContentJson = JsonSerializer.Serialize(RefreshRequestContent, JsonOptions);
			var RefreshRequestStringContent = new StringContent(RefreshRequestContentJson, Encoding.UTF8, "application/json");
			try
			{
				var RefreshResponse = Client.PostAsync(RefreshEndpoint, RefreshRequestStringContent).Result;
				if (RefreshResponse.IsSuccessStatusCode)
				{
					string RefreshResponseString = await RefreshResponse.Content.ReadAsStringAsync();
					var RefreshResponseEnvelope = JsonSerializer.Deserialize<SmartlingResponseEnvelope<SmartlingDataEnvelope<SmartlingAuthenticationToken>>>(RefreshResponseString, JsonOptions);
					AuthenticationToken = RefreshResponseEnvelope.Response.Data;
					AuthenticationToken.LastSuccessfulUpdateTime = DateTime.UtcNow;
					Client.DefaultRequestHeaders.Authorization = new AuthenticationHeaderValue(AuthenticationToken.TokenType, AuthenticationToken.AccessToken);
					Logger.LogInformation("Successfully refreshed authentication token!");
				}
				else
				{
					Logs.Add("Failed to refresh authentication token.");
					await AppendRequestErrorsToLog(RefreshResponse, Logs);
				}
			}
			catch (Exception Ex)
			{
				Logs.Add($"Failed to refresh authentication token. {Ex}");
			}
		}

		protected SmartlingConfig Config;
		protected HttpClient Client;
		private JsonSerializerOptions JsonOptions;
		private SmartlingAuthenticationToken AuthenticationToken;
		private readonly SemaphoreSlim AuthenticationTokenSemaphore= new SemaphoreSlim(1, 1);
		private readonly Object LoggerLock = new object();

		// Cache of existing Smartling file URIs keyed by project id
		private static readonly Dictionary<string, HashSet<string>> CachedExistingFileUrisByProject = new Dictionary<string, HashSet<string>>();
		private static readonly SemaphoreSlim ExistingFileUrisSemaphore = new SemaphoreSlim(1, 1);

		// What the changed-PO check made of each file it downloaded, keyed by absolute path, so the download step neither
		// fetches it again nor loses what it came to. Per instance, so it only ever covers the run that downloaded them.
		private readonly ConcurrentDictionary<string, DownloadOutcome> CheckedDownloadOutcomes = new ConcurrentDictionary<string, DownloadOutcome>(StringComparer.OrdinalIgnoreCase);

	}
}
