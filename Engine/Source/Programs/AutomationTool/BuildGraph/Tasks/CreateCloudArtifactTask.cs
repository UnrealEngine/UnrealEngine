// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Mime;
using System.Threading.Tasks;
using System.Xml;
using AutomationTool.Tasks.CloudDDC;
using EpicGames.Compression;
using EpicGames.Core;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;
using IoHash = EpicGames.Core.IoHash;

#nullable enable

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a <see cref="CreateCloudArtifactTask"/>.
	/// </summary>
	public class CreateCloudArtifactTaskParameters
	{
		/// <summary>
		/// Name of the artifact
		/// </summary>
		[TaskParameter]
		public string Name { get; set; } = null!;

		/// <summary>
		/// The artifact type. Determines the permissions and expiration policy for the artifact.
		/// </summary>
		[TaskParameter]
		public string Type { get; set; } = null!;

		/// <summary>
		/// Description for the artifact. Will be shown through the Horde dashboard.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Description { get; set; }

		/// <summary>
		/// The platform the artifact is created for
		/// </summary>
		[TaskParameter]
		public string Platform { get; set; } = null!;

		/// <summary>
		/// The project this artifact is created for
		/// </summary>
		[TaskParameter(Optional = true)]
		public FileReference Project { get; set; } = null!;

		/// <summary>
		/// The platform the artifact is created for
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Host { get; set; }

		/// <summary>
		/// The platform the artifact is created for
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Namespace { get; set; }

		/// <summary>
		/// The access token to use
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? AccessToken { get; set; }

		/// <summary>
		/// Base path for the uploaded files. All the tagged files must be under this directory. Defaults to the workspace root directory.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? BaseDir { get; set; }

		/// <summary>
		/// Stream containing the artifact.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? StreamId { get; set; }

		/// <summary>
		/// Commit for the uploaded artifact.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Commit { get; set; }
		/// <summary>
		/// Files to include in the artifact.
		/// </summary>
		[TaskParameter(ValidationType = TaskParameterValidationType.FileSpec)]
		public string Files { get; set; } = null!;

		/// <summary>
		/// Other metadata for the artifact, separated by semicolons.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Metadata { get; set; }

		/// <summary>
		/// Force the blobs to be uploaded no matter if they exist or not
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool Force { get; set; } = false;

		/// <summary>
		/// The streamid used for your mainline, used to build content as patches on top of this branch if no other baselines exist.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string BaselineBranch { get; set; } = null!;

		/// <summary>
        /// Set to upload more blobs in parallel, defaults to number of cores. Set to -1 to go as wide as possible.
        /// </summary>
        [TaskParameter(Optional = true)]
        public int MaxBlobUploadParallelism { get; set; } = Environment.ProcessorCount;

		/// <summary>
		/// Enable to use multipart endpoints if valuable
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool AllowMultipart { get; set; } = false;

		/// <summary>
		/// Use the zen cli to upload the build. Generally faster but experimental.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool UseZenCli { get; set; } = false;

		/// <summary>
		/// Set the explicit http version to use. None to use http handshaking.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string HttpVersion { get; set; } = "None";
	}

	/// <summary>
	/// Uploads an artifact to Cloud DDC
	/// </summary>
	[TaskElement("CreateCloudArtifact", typeof(CreateCloudArtifactTaskParameters))]
	public class CreateCloudArtifactTask : BgTaskImpl
	{
		readonly CreateCloudArtifactTaskParameters _parameters;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="parameters">Parameters for this task.</param>
		public CreateCloudArtifactTask(CreateCloudArtifactTaskParameters parameters)
			=> _parameters = parameters;

		/// <summary>
		/// ExecuteAsync the task.
		/// </summary>
		/// <param name="job">Information about the current job.</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include.</param>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			ArtifactName name = new ArtifactName(_parameters.Name);
			ArtifactType type = new ArtifactType(_parameters.Type);
			List<string> metadataParam = (_parameters.Metadata ?? String.Empty).Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).ToList();

			Dictionary<string, object> metadata = new Dictionary<string, object>();
			string project = _parameters.Project.GetFileNameWithoutExtension();
			string platform = _parameters.Platform;

			ProjectProperties properties = ProjectUtils.GetProjectProperties(_parameters.Project);
			ConfigHierarchy config = properties.EngineConfigs[HostPlatform.Current.HostEditorPlatform];
			bool foundConfig = config.TryGetValueGeneric("StorageServers", "Cloud", out CloudConfiguration cloudConfig);

			foreach (string line in metadataParam)
			{
				string[] s = line.Split(":");
				if (s.Length > 1 && !String.IsNullOrEmpty(s[0]))
				{
					metadata.Add(s[0], s[1]);
					continue;
				}
				s = line.Split("=");
				if (s.Length > 1 && !String.IsNullOrEmpty(s[0]))
				{
					metadata.Add(s[0], s[1]);
					continue;
				}
				Logger.LogWarning("Unable to convert metadata line: \'{Line}\' to key-value. Please use : or = to separate key and value. Ignoring.", line);
			}

			metadata.Add("type", type);
			if (!String.IsNullOrEmpty(_parameters.Description))
			{
				metadata.Add("description", _parameters.Description);
			}

			// Add keys for the job that's executing
			string? jobId = Environment.GetEnvironmentVariable("UE_HORDE_JOBID");
			if (!String.IsNullOrEmpty(jobId))
			{
				metadata.Add("job", jobId);

				string? stepId = Environment.GetEnvironmentVariable("UE_HORDE_STEPID");
				if (!String.IsNullOrEmpty(stepId))
				{
					metadata.Add("step", stepId);
				}
			}

			// Figure out the current change and stream id
			StreamId streamId;
			if (!String.IsNullOrEmpty(_parameters.StreamId))
			{
				streamId = new StreamId(_parameters.StreamId);
			}
			else
			{
				string? streamIdEnvVar = Environment.GetEnvironmentVariable("UE_HORDE_STREAMID");
				if (!String.IsNullOrEmpty(streamIdEnvVar))
				{
					streamId = new StreamId(streamIdEnvVar);
				}
				else
				{
					throw new AutomationException("Missing UE_HORDE_STREAMID environment variable; unable to determine current stream.");
				}
			}
			metadata.Add("stream", streamId);
			
			string baselineBranch = _parameters.BaselineBranch;
			if (foundConfig && String.IsNullOrEmpty(baselineBranch))
			{
				// no explicit baseline branch set and we have found a storage server config, using that value
				baselineBranch = cloudConfig.BuildsBaselineBranch;
			}
			if (String.IsNullOrEmpty(baselineBranch))
			{
				Logger.LogWarning("No baseline branch set, falling back to current stream as baseline. This will generate in-optimal de-dup for branches, make sure to set this to your mainline by specifying the property or setting this in your StorageServer section in your engine ini");
				baselineBranch = streamId.ToString();
			}

			CommitId commitId;
			if (!String.IsNullOrEmpty(_parameters.Commit))
			{
				commitId = new CommitId(_parameters.Commit);
				metadata.Add("commit", commitId);
			}
			else
			{
				try
				{
					int change = CommandUtils.P4Env.Changelist;
					if (change > 0)
					{
						commitId = CommitId.FromPerforceChange(CommandUtils.P4Env.Changelist);
						metadata.Add("commit", commitId.GetPerforceChange());
					}
				}
				catch (AutomationException)
				{
					// not an error to not use p4, commit is just metadata
				}
				
				// no commit specified, not required so ignoring
			}

			string publishHostEnvVar = "UE-CloudPublishHost";
			if (!OperatingSystem.IsWindows())
			{
				publishHostEnvVar = publishHostEnvVar.Replace("-", "_", StringComparison.OrdinalIgnoreCase);
			}
			string host;
			if (!String.IsNullOrEmpty(_parameters.Host))
			{
				host = _parameters.Host;
			}
			else if (!String.IsNullOrEmpty(Environment.GetEnvironmentVariable(publishHostEnvVar)))
			{
				host = Environment.GetEnvironmentVariable(publishHostEnvVar)!;
			}
			else if (foundConfig && !String.IsNullOrEmpty(cloudConfig.Host))
			{
				host = cloudConfig.Host;
				if (host.Contains(';', StringComparison.OrdinalIgnoreCase))
				{
					// if its a list pick the first element
					host = host.Split(";").First();
				}
			}
			else
			{
				throw new AutomationException("Missing UE-CloudPublishHost environment variable; unable to determine cloud host. Please specify this environment variable or define it in your StorageServer section in your engine ini");
			}

			string publishNamespaceEnvVar = "UE-CloudPublishNamespace";
			if (!OperatingSystem.IsWindows())
			{
				publishNamespaceEnvVar = publishNamespaceEnvVar.Replace("-", "_", StringComparison.OrdinalIgnoreCase);
			}
			string ns;
			if (!String.IsNullOrEmpty(_parameters.Namespace))
			{
				ns = _parameters.Namespace;
			}
			else if (!String.IsNullOrEmpty(Environment.GetEnvironmentVariable(publishNamespaceEnvVar)))
			{
				ns = Environment.GetEnvironmentVariable(publishNamespaceEnvVar)!;
			}
			else if (foundConfig && !String.IsNullOrEmpty(cloudConfig.BuildsNamespace))
			{
				ns = cloudConfig.BuildsNamespace;
			}
			else
			{
				throw new AutomationException("Missing UE-CloudPublishNamespace environment variable; unable to default namespace please specify it in the task or define it in your StorageServer section in your engine ini");
			}

			string accessTokenEnvVar = "UE-CloudDataCacheAccessToken";
			if (!OperatingSystem.IsWindows())
			{
				accessTokenEnvVar = accessTokenEnvVar.Replace("-", "_", StringComparison.OrdinalIgnoreCase);
			}
			string accessToken;
			if (!String.IsNullOrEmpty(_parameters.AccessToken))
			{
				accessToken = _parameters.AccessToken;
			}
			else if (!String.IsNullOrEmpty(Environment.GetEnvironmentVariable(accessTokenEnvVar)))
			{
				accessToken = Environment.GetEnvironmentVariable(accessTokenEnvVar)!;
			}
			else
			{
				throw new AutomationException("Missing UE-CloudDataCacheAccessToken environment variable; unable to find access token to use.");
			}

			// Resolve the files to include
			DirectoryReference baseDir = ResolveDirectory(_parameters.BaseDir);
			List<FileReference> files = BgTaskImpl.ResolveFilespec(baseDir, _parameters.Files, tagNameToFileSet).ToList();

			bool validFiles = true;
			foreach (FileReference file in files)
			{
				if (!file.IsUnderDirectory(baseDir))
				{
					Logger.LogError("Artifact file {File} is not under {BaseDir}", file, baseDir);
					validFiles = false;
				}
			}

			if (!validFiles)
			{
				throw new AutomationException($"Unable to create artifact {name} with given file list.");
			}

			// hard coding a part name for know as we need to know the part to download in retrieve artifact
			// This is temporary until zen.exe correctly supports getting all parts.
			string partName = "bg-upload";
			string bucketId = $"{project}.{type}.{streamId}.{platform}";

			long totalSize = files.Sum(x => x.ToFileInfo().Length);

			metadata.Add("totalSize", totalSize);
			string createdAtString = DateTime.UtcNow.ToString("O");
			metadata.Add("createdAt", createdAtString);
			if (_parameters.UseZenCli)
			{
				BuildUploader.UploadBuild(host, baseDir, partName, ns, bucketId, metadata, accessToken, new BuildUploader.BuildInfo
				{
					Name = name.ToString(),
					ProjectName = project,
					Branch = streamId.ToString(),
					BaselineBranch = baselineBranch,
					Platform = platform
				}, allowMultipart: _parameters.AllowMultipart, assumeHttp2: String.Equals(_parameters.HttpVersion, "http2-only", StringComparison.OrdinalIgnoreCase), forceClean: _parameters.Force);
				return;
			}

			CbObjectId buildId = CbObjectId.NewObjectId();
			using HttpClient httpClient = BuildHttpClient(host, ns, bucketId, buildId, accessToken);
			Logger.LogInformation("Creating artifact {ArtifactId} '{ArtifactName}' ({ArtifactType}) from {NumFiles} files ({TotalSize:n1}mb). Namespace: {NamespaceId}, Bucket: {Bucket}", buildId, name, type, files.Count, totalSize / (1024.0 * 1024.0), ns, bucketId);

			// Do the work
			Stopwatch timer = Stopwatch.StartNew();

			// Compute file hashes
			Dictionary<FileReference, IoHash> hashCache = await ComputeHashCacheAsync(files);

			double hashTimeSecs = timer.Elapsed.TotalSeconds;
			Logger.LogInformation("Hash cache built for build '{ArtifactName}' in {Duration:n1}s.", buildId, hashTimeSecs);

			// Create the build
			uint chunkSizeHint = await UploadBuildAsync(httpClient, project, streamId.ToString(), baselineBranch, platform, name.ToString(), metadata);

			long totalSizeUploaded = 0;
			CbObjectId buildPartId = CbObjectId.NewObjectId();
			if (_parameters.Force)
			{
				// force all parts to be uploaded, unlikely that blobs will be missing after this.
				// this is faster for blobs that are very likely to be unique and when your connectivity to CloudDDC is very fast
				Logger.LogInformation("Force uploading all {CountOfParts} parts of artifact '{ArtifactId}'. ", files.Count, buildId);

				long sizeUploaded = 0;
				TimeSpan blobUploadStart = timer.Elapsed;
				await Parallel.ForEachAsync(files, new ParallelOptions {MaxDegreeOfParallelism = _parameters.MaxBlobUploadParallelism}, async (file, _) =>
				{
					IoHash hashOfFile = hashCache[file];
					long uploadedBytes = await UploadBlobAsync(httpClient, buildPartId, file, hashOfFile);
					sizeUploaded += uploadedBytes;
				});

				totalSizeUploaded += sizeUploaded;
				double uploadTimeBlobsSecs = (timer.Elapsed - blobUploadStart).TotalSeconds;
				Logger.LogInformation("Force uploaded blobs for artifact {ArtifactId} in {Time:n1}s ({Rate:n1}mb/s, {RateMbps:n1}mbps, {TotalSize:n1}mb)", buildId, uploadTimeBlobsSecs, sizeUploaded / (uploadTimeBlobsSecs * 1024.0 * 1024.0), (sizeUploaded * 8.0) / (uploadTimeBlobsSecs * 1024.0 * 1024.0), sizeUploaded / (1024.0 * 1024.0));
			}

			TimeSpan partCreationStart = timer.Elapsed;
			// Create the build part
			(List<IoHash> missingParts, IoHash partHash) = await UploadBuildPartObjectAsync(httpClient, name, buildPartId, baseDir, files, hashCache, chunkSizeHint);

			double partCreationSecs = (timer.Elapsed - partCreationStart).TotalSeconds;
			Logger.LogInformation("Spent {Time:n1}s finding {CountOfMissingParts} missing part(s) for build '{ArtifactName}'.", partCreationSecs, missingParts.Count, name);

			const int MaxAttempts = 5;
			for (int i = 0; i < MaxAttempts; i++)
			{
				// upload missing parts
				if (missingParts.Count != 0)
				{
					Logger.LogInformation("{NumMissingParts} parts missing from build '{ArtifactName}'. Starting upload.", missingParts.Count, name);

					List<KeyValuePair<IoHash, FileReference>> filesToDownload = new();

					foreach (FileReference f in files)
					{
						IoHash hashOfFile = hashCache[f];

						if (missingParts.Contains(hashOfFile))
						{
							filesToDownload.Add(new KeyValuePair<IoHash, FileReference>(hashOfFile, f));
						}
					}

					long sizeUploaded = 0;
					TimeSpan blobUploadStart = timer.Elapsed;
					await Parallel.ForEachAsync(filesToDownload, new ParallelOptions {MaxDegreeOfParallelism = _parameters.MaxBlobUploadParallelism}, async (pair, _) =>
					{
						long uploadedBytes = await UploadBlobAsync(httpClient, buildPartId, pair.Value, pair.Key);
						sizeUploaded += uploadedBytes;
					});

					totalSizeUploaded += sizeUploaded;
					double uploadTimeBlobsSecs = (timer.Elapsed - blobUploadStart).TotalSeconds;
					Logger.LogInformation("Uploaded blobs for artifact {ArtifactId} in {Time:n1}s ({Rate:n1}mb/s, {RateMbps:n1}mbps, {TotalSize:n1}mb)", buildId, uploadTimeBlobsSecs, sizeUploaded / (uploadTimeBlobsSecs * 1024.0 * 1024.0), (sizeUploaded * 8.0) / (uploadTimeBlobsSecs * 1024.0 * 1024.0), sizeUploaded / (1024.0 * 1024.0));
					// verify that all parts are now found
					missingParts = await FinalizeBuildPartAsync(httpClient, buildPartId, partHash);
				}

				if (missingParts.Count == 0)
				{
					Logger.LogInformation("Part {PartId} successfully uploaded for build '{ArtifactName}'.", buildPartId, buildId);

					// upload successful
					break;
				}
			}

			// Flag the build as uploaded, making it read only
			await FinalizeBuildAsync(httpClient);

			double uploadTimeSecs = timer.Elapsed.TotalSeconds;
			Logger.LogInformation("Uploaded artifact {ArtifactId} in {Time:n1}s ({Rate:n1}mb/s, {RateMbps:n1}mbps)", buildId, timer.Elapsed.TotalSeconds, totalSizeUploaded / (uploadTimeSecs * 1024.0 * 1024.0), (totalSizeUploaded * 8.0) / (uploadTimeSecs * 1024.0 * 1024.0));
		}

		static HttpClient BuildHttpClient(string host, string ns, string bucketId, CbObjectId buildId, string accessToken)
		{
			HttpClient httpClient = new HttpClient();
			httpClient.BaseAddress = new Uri($"{host}/api/v2/builds/{ns}/{bucketId}/{buildId}/");

			CbObjectId sessionId = CbObjectId.NewObjectId();
			Logger.LogInformation("Using SessionId {SessionId} please include this in any error reports.", sessionId);
			string authScheme = "Bearer"; // TODO: for a proper implementation this should be configurable
			httpClient.DefaultRequestHeaders.Add("Authorization", $"{authScheme} {accessToken}");
			httpClient.DefaultRequestHeaders.Add("UE-Session", sessionId.ToString());
			httpClient.DefaultRequestHeaders.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
			httpClient.Timeout = TimeSpan.FromMinutes(5.0); // bump timeout for each request as we sometimes have larger files to upload
			return httpClient;
		}

		static async Task<Dictionary<FileReference, IoHash>> ComputeHashCacheAsync(List<FileReference> files)
		{
			ConcurrentDictionary<FileReference, IoHash> cache = new();

			await Parallel.ForEachAsync(files, async (file, token) =>
			{
				await using Stream s = file.ToFileInfo().OpenRead();
				IoHash hash = await IoHash.ComputeAsync(s, token);
				cache.TryAdd(file, hash);
			});

			return cache.ToDictionary();
		}

		static async Task<uint> UploadBuildAsync(HttpClient httpClient, string projectName, string branch, string baselineBranch, string platform, string name, Dictionary<string, object> metadata)
		{
			CbWriter writer = new CbWriter();
			writer.BeginObject();
			writer.WriteString("project", projectName);
			writer.WriteString("branch", branch);
			writer.WriteString("baselineBranch", baselineBranch);
			writer.WriteString("platform", platform);
			writer.WriteString("name", name);
			foreach (KeyValuePair<string, object> pair in metadata)
			{
				if (pair.Value is int value)
				{
					writer.WriteInteger(pair.Key, value);
					continue;
				}
				writer.WriteString(pair.Key, pair.Value.ToString());
			}
			writer.EndObject();

			CbObject buildObject = writer.ToObject();

			using HttpContent requestContent = new ByteArrayContent(buildObject.GetView().ToArray());
			requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
			using HttpResponseMessage result = await httpClient.PutAsync(new Uri($"", UriKind.Relative), requestContent);
			result.EnsureSuccessStatusCode();
			// TODO: return chunk size once Jupiter is updated to respond with it
			//PutBuildResponse response = await result.Content.ReadAsCompactBinaryAsync<PutBuildResponse>();
			//return response.ChunkSize;
			return 0;
		}

		static async Task FinalizeBuildAsync(HttpClient httpClient)
		{
			using HttpResponseMessage result = await httpClient.PostAsync(new Uri("finalize", UriKind.Relative), null);
			result.EnsureSuccessStatusCode();
		}

		static async Task<(List<IoHash>, IoHash)> UploadBuildPartObjectAsync(HttpClient httpClient, ArtifactName artifactName, CbObjectId buildPartId, DirectoryReference baseDir, List<FileReference> files, Dictionary<FileReference, IoHash> hashCache, uint chunkSizeHint)
		{
			CbWriter writer = new CbWriter();
			writer.BeginObject();
			writer.BeginObject("files");

			writer.BeginUniformArray("paths", CbFieldType.String);
			foreach (FileReference file in files)
			{
				// paths are always forwarded slashes
				string path = file.MakeRelativeTo(baseDir).Replace('\\','/');
				writer.WriteStringValue(path);
			}
			writer.EndUniformArray();

			// encode chmod attributes if we are running on non-windows
			if (!OperatingSystem.IsWindows())
			{
				writer.BeginUniformArray("chmod", CbFieldType.IntegerPositive);
				foreach (FileReference file in files)
				{
					writer.WriteIntegerValue((uint)File.GetUnixFileMode(file.FullName));
				}
				writer.EndUniformArray();
			}
			else if (OperatingSystem.IsWindows())
			{
				// encode windows file attributes when running on windows
				writer.BeginUniformArray("attr", CbFieldType.IntegerPositive);
				foreach (FileReference file in files)
				{
					// paths are always forwarded slashes
					writer.WriteIntegerValue((uint)File.GetAttributes(file.FullName));
				}
				writer.EndUniformArray();
			}

			writer.BeginUniformArray("rawhashes", CbFieldType.BinaryAttachment);
			foreach (FileReference file in files)
			{
				IoHash hash = hashCache[file];
				writer.WriteBinaryAttachmentValue(hash);
			}
			writer.EndUniformArray();

			writer.BeginUniformArray("rawsizes", CbFieldType.IntegerPositive);
			foreach (FileReference file in files)
			{
				// 0 if not chunked, the chunk size if chunked
				writer.WriteIntegerValue(file.ToFileInfo().Length);
			}
			writer.EndUniformArray();
			writer.WriteInteger("chunksizehint", chunkSizeHint);

			writer.EndObject(); // files
			writer.EndObject();

			CbObject buildPartObject = writer.ToObject();
			IoHash partHash = IoHash.Compute(buildPartObject.GetView().Span);
			string partName = artifactName.ToString();

			using HttpContent requestContent = new ByteArrayContent(buildPartObject.GetView().ToArray());
			requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
			using HttpResponseMessage result = await httpClient.PutAsync(new Uri($"parts/{buildPartId}/{partName}", UriKind.Relative), requestContent);
			result.EnsureSuccessStatusCode();

			NeedsResponse response = await result.Content.ReadAsCompactBinaryAsync<NeedsResponse>();
			return (response.Needs, partHash);
		}

		static async Task<List<IoHash>> FinalizeBuildPartAsync(HttpClient httpClient, CbObjectId partId, IoHash partHash)
		{
			using HttpResponseMessage result = await httpClient!.PostAsync(new Uri($"parts/{partId}/finalize/{partHash}", UriKind.Relative), null);
			result.EnsureSuccessStatusCode();

			NeedsResponse response = await result.Content.ReadAsCompactBinaryAsync<NeedsResponse>();
			return response.Needs;
		}

		static async Task<long> UploadBlobAsync(HttpClient httpClient, CbObjectId partId, FileReference fileReference, IoHash hashOfFile)
		{
			FileInfo fi = fileReference.ToFileInfo();
			await using Stream sourceStream = fi.OpenRead();
			long rawLength = fi.Length;
			bool compressContent = true;
			long contentLength;
			Stream? streamToSend = null;
			string? tempFileName = null;
			try
			{
				MediaTypeHeaderValue contentType;

				bool useTempFile = rawLength > UseTempFileAtBytes;

				if (compressContent)
				{
					if (useTempFile)
					{
						tempFileName = Path.GetTempFileName();
						FileInfo tempFileInfo = new FileInfo(tempFileName!);
						{
							await using Stream s = tempFileInfo.OpenWrite();
							CompressedBuffer.CompressContent(s, OodleCompressorType.Kraken, OodleCompressionLevel.VeryFast, sourceStream);
						}

						tempFileInfo.Refresh();
						streamToSend = tempFileInfo.OpenRead();
						contentLength = tempFileInfo.Length;
					}
					else
					{
						MemoryStream ms = new MemoryStream();
						CompressedBuffer.CompressContent(ms, OodleCompressorType.Kraken, OodleCompressionLevel.VeryFast, sourceStream);
						ms.Position = 0;
						
						streamToSend = ms;
						contentLength = ms.Length;
					}

					contentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompressedBuffer);

				}
				else
				{
					// submit the uncompressed content
					streamToSend = sourceStream;
					contentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Octet);
					contentLength = fi.Length;
				}

				/*if (rawLength > MultipartAtBytes)
				{
					await MultipartUploadFileAsync(httpClient, partId, hashOfFile, streamToSend, contentType, idealChunkSize);
				}
				else*/
				{
					using HttpContent requestContent = new StreamContent(streamToSend);
					requestContent.Headers.ContentType = contentType;

					using HttpResponseMessage result = await httpClient!.PutAsync(new Uri($"parts/{partId}/blobs/{hashOfFile}", UriKind.Relative), requestContent);
					result.EnsureSuccessStatusCode();
				}
			}
			finally
			{
				if (streamToSend != null)
				{
					await streamToSend.DisposeAsync();
				}

				if (tempFileName != null)
				{
					if (File.Exists(tempFileName))
					{
						File.Delete(tempFileName);
					}
				}
			}

			return contentLength;
		}

		// TODO: Multipart uploads not fully implemented in Jupiter yet
		/*private static async Task MultipartUploadFileAsync(HttpClient httpClient, CbObjectId partId, IoHash hashOfFile, Stream streamToSend, MediaTypeHeaderValue contentType, int idealChunkSize)
		{
			if (!streamToSend.CanSeek)
				throw new ArgumentException("Stream must be seekable");
			Logger.LogInformation("Multipart uploading blob {Hash}.", hashOfFile);

			IoHash hashOfCompressedContent = await IoHash.ComputeAsync(streamToSend);
			// reset the stream so we can send it
			streamToSend.Position = 0;

			string uploadId;
			string blobName;
			List<string> partQueryStrings;
			// start the multipart upload
			{
				using HttpContent requestContent = new ByteArrayContent(Array.Empty<byte>());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await httpClient!.PostAsync(new Uri($"parts/{partId}/blobs/{hashOfFile}/startMultipartUpload", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
				MultipartUploadIdResponse response = await result.Content.ReadAsCompactBinaryAsync<MultipartUploadIdResponse>();
				uploadId = response.UploadId;
				blobName = response.BlobName;
				partQueryStrings = response.PartQueryStrings;
			}

			// upload parts
			// split the large file into the smallest chunks allowed
			long bytesLeft = streamToSend.Length;

			byte[] chunk = Array.Empty<byte>();
			long bytesToRead = Math.Min(idealChunkSize, bytesLeft);
			while (bytesToRead > 0)
			{
				try
				{
					chunk = ArrayPool<byte>.Shared.Rent((int)bytesToRead);
					using HttpContent requestContent = new ByteArrayContent(chunk);
					requestContent.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Octet);

					using HttpResponseMessage result = await httpClient!.PutAsync(new Uri($"parts/{partId}/blobs/{hashOfFile}/uploadMultipart?{queryString}", UriKind.Relative), requestContent);
					
					result.EnsureSuccessStatusCode();
				}
				finally
				{
					bytesLeft -= bytesToRead;
					bytesToRead = Math.Min(idealChunkSize, bytesLeft);
					ArrayPool<byte>.Shared.Return(chunk);
				}
			}
			
			// complete the multipart upload
			{
				CompleteMultipartUploadRequest request = new CompleteMultipartUploadRequest() {BlobName = blobName, IsCompressed = isCompressed, UploadId = uploadId};
				byte[] buf = CbSerializer.SerializeToByteArray(request);
				using HttpContent requestContent = new ByteArrayContent(buf);
				requestContent.Headers.ContentType = contentType;

				using HttpResponseMessage result = await httpClient!.PostAsync(new Uri($"parts/{partId}/blobs/{hashOfFile}/completeMultipart", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			Logger.LogInformation("Multipart uploading of blob {Hash} finished.", hashOfFile);
		}*/

		private const long UseTempFileAtBytes = Int32.MaxValue; // use a backing file when the uncompressed file is too large to fit into memory

		/// <inheritdoc/>
		public override void Write(XmlWriter writer)
			=> Write(writer, _parameters);

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames()
			=> FindTagNamesFromFilespec(_parameters.Files);

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames()
			=> Enumerable.Empty<string>();
	}

	static class BuildUploader
	{
		internal struct BuildInfo
		{
			public string ProjectName { get; set; }
			public string Name { get; set; }
			public string Platform { get; set; }
			public string Branch { get; set; }
			public string BaselineBranch { get; set; }
		}
		public static void UploadBuild(string host, DirectoryReference baseDir, string partName, string namespaceId, string bucketId,
			Dictionary<string, object> metadata, string accessToken, BuildInfo info, bool allowMultipart = false, bool assumeHttp2 = false,
			bool forceClean = false)
		{
			//zen builds upload --url jupiter.devtools.epicgames.com --namespace ue.oplog --bucket lyra.oplog.dan-test.windows --access-token-path C:\Users\dan.engelbrecht\jupiter-token.json F:\Saved\StagedBuilds\++Fortnite+Main-CL-39316088\WindowsClient --create-build

			string metadataJsonPath = Path.Combine(Path.GetTempPath(), Path.GetTempFileName());
			try
			{
				FileInfo zenExe = new FileInfo("Engine/Binaries/Win64/zen.exe");

				{
					using JsonWriter jsonWriter = new JsonWriter(metadataJsonPath);
					jsonWriter.WriteObjectStart();
					jsonWriter.WriteValue("project", info.ProjectName);
					jsonWriter.WriteValue("branch", info.Branch);
					jsonWriter.WriteValue("baselineBranch", info.BaselineBranch);
					jsonWriter.WriteValue("platform", info.Platform);
					jsonWriter.WriteValue("name", info.Name);

					string[] notAllowedKeys = ["name", "branch", "baselineBranch", "platform", "project"];

					foreach (KeyValuePair<string, object> pair in metadata)
					{
						if (notAllowedKeys.Contains(pair.Key.ToLower()))
						{
							Log.Logger.LogWarning("Metadata contained key '{Key}' which is not allowed as its specified by the system. Ignoring.", pair.Key);
							continue;
						}

						if (pair.Value is int value)
						{
							jsonWriter.WriteValue(pair.Key, value);
							continue;
						}
						jsonWriter.WriteValue(pair.Key, pair.Value.ToString());

					}
					jsonWriter.WriteObjectEnd();
				}

				string metadataString = File.ReadAllText(metadataJsonPath);
				string http2Options = assumeHttp2 ? "--assume-http2" : "";
				// pass the access token via environment variable to avoid showing it on the cli
				string cmdline = $"builds upload --url {host} --namespace {namespaceId} --bucket {bucketId} --build-part-name {partName} --metadata-path {metadataJsonPath} --access-token-env UE-CloudDataCacheAccessToken --create-build --plain-progress --allow-multipart={allowMultipart} {http2Options} --clean={forceClean} {baseDir}";
				Log.Logger.LogInformation("Using metadata '{Metadata}'", metadataString);
				CommandUtils.RunAndLog(CommandUtils.CmdEnv, zenExe.FullName,cmdline , Options: CommandUtils.ERunOptions.Default, EnvVars: new Dictionary<string, string> {{"UE-CloudDataCacheAccessToken", accessToken}});
			}
			finally
			{
				File.Delete(metadataJsonPath);
			}
		}
	}
	namespace CloudDDC
	{
		class StartMultipartUploadRequest
		{
			[CbField("blobLength")]
			public ulong BlobLength { get; set; }
		}

		class MultipartUploadIdResponse
		{
			[CbField("uploadId")]
			public string UploadId { get; set; } = null!;

			[CbField("blobName")]
			public string BlobName { get; set; } = null!;
		
			[CbField("blobQueryStrings")]
#pragma warning disable CA2227
			public List<string> PartQueryStrings { get; set; } = new List<string>();
#pragma warning restore CA2227
		}

		class PutBuildResponse
		{
			[CbField("chunkSize")]
			public uint ChunkSize { get; set; }
		}

		class NeedsResponse
		{
			public NeedsResponse()
			{
				Needs = new List<IoHash>();
			}

			public NeedsResponse(List<IoHash> needs)
			{
				Needs = needs;
			}

			[CbField("needs")]
			public List<IoHash> Needs { get; set; }
		}

		class CompleteMultipartUploadRequest
		{
			[CbField("blobName")]
			public string BlobName { get; set; } = null!;

			[CbField("uploadId")]
			public string UploadId { get; set; } = null!;

			[CbField("isCompressed")]
			public bool IsCompressed { get; set; }
		}

		static class CustomMediaTypeNames
		{
			/// <summary>
			/// Media type for compact binary
			/// </summary>
			public const string UnrealCompactBinary = "application/x-ue-cb";

			/// <summary>
			/// Media type for compressed buffers
			/// </summary>
			public const string UnrealCompressedBuffer = "application/x-ue-comp";
		}
	}
}
