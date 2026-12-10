// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Xml;
using CommunityToolkit.HighPerformance;
using CommunityToolkit.HighPerformance.Buffers;
using EpicGames.Compression;
using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

#nullable enable

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that uploads symbols to the cloud
	/// </summary>
	public class UploadCloudSymbolsTaskParameters
	{
		/// <summary>
		/// List of output files. PDBs will be extracted from this list.
		/// </summary>
		[TaskParameter(ValidationType = TaskParameterValidationType.FileSpec)]
		public string Files { get; set; } = null!;

		/// <summary>
		/// The cloud host to which symbols should be uploaded
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Host { get; set; }

		/// <summary>
		/// The access token to use
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? AccessToken { get; set; }

		/// <summary>
		/// The destination namespace to which symbols should be uploaded
		/// </summary>
		[TaskParameter]
		public string? Namespace { get; set; } = null!;
	}

	/// <summary>
	/// Task that strips symbols from a set of files.
	/// </summary>
	[TaskElement("UploadCloudSymbols", typeof(UploadCloudSymbolsTaskParameters))]
	public class UploadCloudSymbolsTask : BgTaskImpl
	{
		/// <summary>
		/// Parameters for this task
		/// </summary>
		readonly UploadCloudSymbolsTaskParameters _parameters;

		private const int ChunkSize = 64 * 1024 * 1024;

		/// <summary>
		/// Construct a spawn task
		/// </summary>
		/// <param name="parameters">Parameters for the task</param>
		public UploadCloudSymbolsTask(UploadCloudSymbolsTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <summary>
		/// ExecuteAsync the task.
		/// </summary>
		/// <param name="job">Information about the current job</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include</param>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			// Find the matching files
			HashSet<FileReference> files = ResolveFilespec(Unreal.RootDirectory, _parameters.Files, tagNameToFileSet);

			Uri remote = GetCloudHost();
			CbObjectId sessionId = CbObjectId.NewObjectId();

			Logger.LogInformation("Remote: '{Remote}'. SessionId: '{SessionId}'. Namespace: '{Namespace}'.", remote, sessionId, _parameters.Namespace);

			using HttpClient httpClient = new HttpClient();
			httpClient.BaseAddress = remote;
			httpClient.DefaultRequestHeaders.Accept.Clear();
			httpClient.DefaultRequestHeaders.Accept.Add(new MediaTypeWithQualityHeaderValue(CustomMediaTypeNames.UnrealCompactBinary));
			httpClient.DefaultRequestHeaders.Authorization = new AuthenticationHeaderValue("Bearer", GetAccessToken());
			httpClient.DefaultRequestHeaders.Add(CustomHeaders.UnrealSession, sessionId.ToString());
			httpClient.Timeout = Timeout.InfiniteTimeSpan;

			List<FileReference> toUpload = [];
			foreach (FileReference file in files)
			{
				string moduleName = file.GetFileName();

				if (!Path.GetExtension(moduleName).Equals(".pdb", StringComparison.OrdinalIgnoreCase))
				{
					Logger.LogInformation("Skipping file {FileName}", moduleName);
				}
				else
				{
					toUpload.Add(file);
				}
			}

			long totalPhysicalBytes = SystemUtils.GetTotalSystemMemoryBytes();
			long currentCommittedMemory = SystemUtils.GetCurrentCommittedMemoryBytes();

			// Use only RAM to avoid hitting swap
			long freeMemory = totalPhysicalBytes - currentCommittedMemory;
			int maxParallelism;
			if (freeMemory <= 0)
			{
				// We're in swap, life is pain. Do things sequentially
				maxParallelism = 1;
			}
			else
			{
				// Use 60% of the memory available to us to leave some spare in case - we need to store the compressed blocks too,
				// and for PDB data, a compression ratio of 2:1 seems reasonable
				maxParallelism = (int)((freeMemory + (long)ChunkSize - 1) / ChunkSize * 60L / 100L);
			}
			Logger.LogInformation("Parallelizing up to {MaxParallelism} chunks", maxParallelism);
			using SemaphoreSlim semaphore = new(maxParallelism);

			// The parallelism gating is inside UploadFileAsync, we're fine to do an unbounded number of files at once
			await Parallel.ForEachAsync(toUpload, (file, cancellationToken) => UploadFileAsync(httpClient, file, semaphore, cancellationToken));
		}

		private async ValueTask UploadFileAsync(HttpClient httpClient, FileReference file, SemaphoreSlim semaphore, CancellationToken cancellationToken)
		{
			string moduleName = file.GetFileName();
			Logger.LogInformation("Uploading module {ModuleName}", moduleName);

			OffsetAndLength[] chunkSizes = [.. GetChunkSizes(file, ChunkSize)];
			ChunkMetadata[] chunks = new ChunkMetadata[chunkSizes.Length];

			// If we can hold all of our chunks in memory at once, then we don't need to read the file for a second time when putting the chunks
			int totalConcurrency = 1;

			// Wait for the first bit of concurrency, as we absolutely need that. The rest are optional
			await semaphore.WaitAsync(cancellationToken);
			while (totalConcurrency < chunks.Length)
			{
				if (!semaphore.Wait(0, CancellationToken.None))
				{
					break;
				}
				totalConcurrency += 1;
			}

			try
			{
				ParallelOptions parallelOptions = new ParallelOptions
				{
					CancellationToken = cancellationToken,
					MaxDegreeOfParallelism = totalConcurrency,
				};
				// If we can have all of our chunks in parallel then we don't need to read them from disk again
				// It's not valid to retain only some chunks in memory, as that could lead to us blowing our memory limits if the
				// UploadChunkAsync tasks were executed out of order
				bool retainBuffer = totalConcurrency == chunks.Length;

				await Parallel.ForAsync(0, chunks.Length, parallelOptions, async (i, token) =>
				{
					chunks[i] = (await GetChunkAsync(file, chunkSizes[i], retainBuffer, token));
				});
				Dictionary<IoHash, ChunkMetadata> chunksByHash = chunks.ToDictionary(c => c.Hash, c => c);

				Stream stream;
				if (retainBuffer)
				{
					// If we know we have all of our chunks resident in memory, make a stream from them and use that for detecting the PDB metadata
					ReadOnlySequenceBuilder<byte> sequenceBuilder = new();
					foreach (ChunkMetadata chunk in chunks)
					{
						Debug.Assert(chunk.Contents is not null);
						sequenceBuilder.Append(chunk.Contents.Memory);
					}
					stream = sequenceBuilder.Construct().AsStream();
				}
				else
				{
					stream = FileReference.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read);
				}
				using Stream streamForDispose = stream;
				(string pdbIdentifier, int pdbAge) = ExtractModuleInformation(moduleName, stream);
				byte[] putSymbolsPayload = CreatePutSymbolsPayload(chunks, moduleName, pdbIdentifier, pdbAge, stream.Length);

				// The server only links chunks to the ref if they exist when the ref is put, and only finalizes it once nothing is
				// missing, so put the ref again after uploading what it asked for. Chunks can be garbage collected in between, hence the loop.
				const int MaxPutAttempts = 3;
				NeedsResponse putModuleResponse = await PutModuleAsync(httpClient, moduleName, putSymbolsPayload, cancellationToken);
				for (int attempt = 1; putModuleResponse.Needs.Count > 0; attempt++)
				{
					if (attempt >= MaxPutAttempts)
					{
						throw new AutomationException("Module {0} still has {1} missing chunk(s) after {2} attempts: {3}", moduleName, putModuleResponse.Needs.Count, attempt, String.Join(", ", putModuleResponse.Needs));
					}

					await Parallel.ForEachAsync(putModuleResponse.Needs, parallelOptions, async (ioHash, token) =>
						await UploadChunkAsync(httpClient, file, moduleName, chunksByHash, ioHash, token));

					putModuleResponse = await PutModuleAsync(httpClient, moduleName, putSymbolsPayload, cancellationToken);
				}
			}
			finally
			{
				foreach (ChunkMetadata chunk in chunks)
				{
					chunk.Dispose();
				}
				for (int i = 0; i < totalConcurrency; ++i)
				{
					semaphore.Release();
				}
			}
		}

		private async Task UploadChunkAsync(
			HttpClient httpClient,
			FileReference file,
			string moduleName,
			Dictionary<IoHash, ChunkMetadata> chunksByHash,
			IoHash ioHash,
			CancellationToken cancellationToken)
		{
			if (chunksByHash.TryGetValue(ioHash, out ChunkMetadata chunkMetadata))
			{
				Logger.LogInformation("Uploading hash {IoHash} for module {ModuleName} with size {Size}", chunkMetadata.Hash, moduleName, chunkMetadata.Length);

				if (chunkMetadata.Contents is not null)
				{
					await PutBlobAsync(httpClient, moduleName, chunkMetadata.Hash, chunkMetadata.Contents.Memory, cancellationToken);
				}
				else
				{
					using MemoryOwner<byte> chunk = MemoryOwner<byte>.Allocate(chunkMetadata.Length);
					using FileStream fileStream = FileReference.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read);
					fileStream.Seek(chunkMetadata.Offset, SeekOrigin.Begin);
					await fileStream.ReadExactlyAsync(chunk.Memory, cancellationToken);
					await PutBlobAsync(httpClient, moduleName, chunkMetadata.Hash, chunk.Memory, cancellationToken);
				}
			}
			else
			{
				throw new AutomationException("Needed chunk with hash {0} was not found in file {1}", ioHash, file.FullName);
			}
		}

		private Uri GetCloudHost()
		{
			string publishHostEnvVar = "UE-CloudPublishHost";
			
			if (!OperatingSystem.IsWindows())
			{
				publishHostEnvVar = publishHostEnvVar.Replace("-", "_", StringComparison.OrdinalIgnoreCase);
			}

			string result;

			if (!String.IsNullOrEmpty(_parameters.Host))
			{
				result = _parameters.Host;
			}
			else if (!String.IsNullOrEmpty(Environment.GetEnvironmentVariable(publishHostEnvVar)))
			{
				result = Environment.GetEnvironmentVariable(publishHostEnvVar)!;
			}
			else
			{
				throw new AutomationException($"Missing {publishHostEnvVar} environment variable; unable to determine cloud host.");
			}

			return new Uri(result);
		}

		private string GetAccessToken()
		{
			string accessTokenEnvVar = "UE-CloudDataCacheAccessToken";
			
			if (!OperatingSystem.IsWindows())
			{
				accessTokenEnvVar = accessTokenEnvVar.Replace("-", "_", StringComparison.OrdinalIgnoreCase);
			}

			string result;
			
			if (!String.IsNullOrEmpty(_parameters.AccessToken))
			{
				result = _parameters.AccessToken;
			}
			else if (!String.IsNullOrEmpty(Environment.GetEnvironmentVariable(accessTokenEnvVar)))
			{
				result = Environment.GetEnvironmentVariable(accessTokenEnvVar)!;
			}
			else
			{
				throw new AutomationException($"Missing {accessTokenEnvVar} environment variable; unable to find access token to use.");
			}

			return result;
		}

		private readonly record struct OffsetAndLength(long Offset, int Length);

		private readonly struct ChunkMetadata(IoHash hash, long offset, int length, MemoryOwner<byte>? contents) : IDisposable
		{
			public IoHash Hash { get; } = hash;
			public long Offset { get; } = offset;
			public int Length { get; } = length;
			public MemoryOwner<byte>? Contents { get; } = contents;

			public void Dispose()
			{
				Contents?.Dispose();
			}
		}

		private static IEnumerable<OffsetAndLength> GetChunkSizes(FileReference file, int fixedChunkSize)
		{
			long offset = 0;
			long length = file.ToFileInfo().Length;
			long minLastChunkSize = Math.Min(128 * 1024, fixedChunkSize / 32);

			while (offset < length)
			{
				long bytesLeft = length - offset;
				long chunkSize = Math.Min(bytesLeft, fixedChunkSize);

				if (bytesLeft - chunkSize < minLastChunkSize)
				{
					chunkSize = bytesLeft;
				}

				yield return new(offset, (int)chunkSize);
				offset += chunkSize;
			}
		}

		private static async ValueTask<ChunkMetadata> GetChunkAsync(FileReference file, OffsetAndLength offsetAndLength, bool retainBuffer, CancellationToken cancellationToken)
		{
			await using FileStream stream = FileReference.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read);
			long offset = offsetAndLength.Offset;
			int length = offsetAndLength.Length;
			stream.Seek(offset, SeekOrigin.Begin);

			MemoryOwner<byte> buffer = MemoryOwner<byte>.Allocate(length);
			try
			{
				await stream.ReadExactlyAsync(buffer.Memory, cancellationToken);

				IoHash hash = IoHash.Compute(buffer.Span);

				if (retainBuffer)
				{
					return new ChunkMetadata(hash, offset, length, buffer);
				}

				buffer.Dispose();
				return new ChunkMetadata(hash, offset, length, null);
			}
			catch
			{
				buffer.Dispose();
				throw;
			}
		}

		private async Task<NeedsResponse> PutModuleAsync(HttpClient httpClient, string moduleName, byte[] putSymbolsPayload,
			CancellationToken cancellationToken = default)
		{
			Uri requestUri = new Uri($"api/v1/symbols/{_parameters.Namespace}/{moduleName}", UriKind.Relative);

			using HttpResponseMessage response = await CallWithRetriesAsync(async (token) =>
			{
				using ByteArrayContent requestContent = new ByteArrayContent(putSymbolsPayload);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				return await httpClient.PutAsync(requestUri, requestContent, token);
			}, requestUri, cancellationToken: cancellationToken);

			return await response.Content.ReadAsCompactBinaryAsync<NeedsResponse>();
		}

		private async Task PutBlobAsync(HttpClient httpClient, string moduleName, IoHash hash, ReadOnlyMemory<byte> chunk,
			CancellationToken cancellationToken = default)
		{
			using MemoryStream compressedStream = new MemoryStream();
			CompressedBuffer.CompressContent(compressedStream, OodleCompressorType.Mermaid, OodleCompressionLevel.VeryFast, chunk);
			byte[] compressedChunk = compressedStream.GetBuffer();
			Uri requestUri = new Uri($"api/v1/symbols/{_parameters.Namespace}/{moduleName}/blobs/{hash}", UriKind.Relative);

			using HttpResponseMessage response = await CallWithRetriesAsync(async (token) =>
			{
				using ByteArrayContent requestContent = new ByteArrayContent(compressedChunk, 0, (int)compressedStream.Length);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompressedBuffer);
				return await httpClient.PutAsync(requestUri, requestContent, token);
			}, requestUri, cancellationToken: cancellationToken);
		}

		private static async Task<HttpResponseMessage> CallWithRetriesAsync(Func<CancellationToken, Task<HttpResponseMessage>> func, Uri requestUri,
			int maxAttempts = 10, double initialBackoffSeconds = 0.5, double maxBackoffSeconds = 60.0,
			CancellationToken cancellationToken = default)
		{
			TimeSpan backoff = TimeSpan.FromSeconds(initialBackoffSeconds);
			TimeSpan maxBackoff = TimeSpan.FromSeconds(maxBackoffSeconds);
			Exception? lastException = null;
			
			for (int attempt = 0; attempt < maxAttempts; attempt++)
			{
				HttpResponseMessage? result = null;
				TimeSpan? retryAfter = null;

				try
				{
					result = await func(cancellationToken);
					result.EnsureSuccessStatusCode();
					return result;
				}
				catch (HttpRequestException e)
				{
					if (!IsRetryable(e))
					{
						result?.Dispose();
						throw new AutomationException(e, "Request to {0} failed with status code {1} and cannot be retried: {2}", requestUri, e.StatusCode?.ToString() ?? "<none>", DescribeException(e));
					}

					// Must be read before the response is disposed
					retryAfter = GetRetryAfter(result);
					result?.Dispose();

					lastException = e;
				}
				catch (IOException e)
				{
					// The connection was dropped while sending the request or reading the response. The outcome on the server is unknown, but the requests are idempotent.
					lastException = e;
				}
				catch (TimeoutException e)
				{
					lastException = e;
				}
				catch (OperationCanceledException e) when (!cancellationToken.IsCancellationRequested)
				{
					// Not a real cancellation; an HTTP timeout surfaces as a TaskCanceledException.
					lastException = e;
				}

				if (attempt < maxAttempts - 1)
				{
					// Honor Retry-After when the server provides it, otherwise add jitter so that parallel uploads do not retry in lockstep.
					TimeSpan delay = retryAfter ?? backoff * (0.5 + Random.Shared.NextDouble());
					if (delay > maxBackoff)
					{
						delay = maxBackoff;
					}

					Logger.LogWarning(
						"Failed to call {Uri} on attempt {Attempt} of {MaxAttempts}: {Error}. Retrying in {Delay:F1}s",
						requestUri,
						attempt + 1,
						maxAttempts,
						DescribeException(lastException),
						delay.TotalSeconds);

					await Task.Delay(delay, cancellationToken);

					backoff *= 2;

					if (backoff > maxBackoff)
					{
						backoff = maxBackoff;
					}
				}
			}

			throw new AutomationException(lastException, "Exhausted {0} retry attempts calling {1}. Last error: {2}", maxAttempts, requestUri, lastException != null ? DescribeException(lastException) : "<none>");
		}

		/// <summary>
		/// Determines whether a failed request is worth retrying. A missing status code means that no response was received (connection reset, DNS failure, etc.),
		/// so the outcome is unknown and the idempotent upload requests can be safely repeated.
		/// </summary>
		private static bool IsRetryable(HttpRequestException e)
		{
			if (e.StatusCode == null)
			{
				return e.HttpRequestError != HttpRequestError.UserAuthenticationError && e.HttpRequestError != HttpRequestError.ConfigurationLimitExceeded;
			}

			switch (e.StatusCode)
			{
				case HttpStatusCode.RequestTimeout:
				case HttpStatusCode.TooManyRequests:
				case HttpStatusCode.InternalServerError:
				case HttpStatusCode.BadGateway:
				case HttpStatusCode.ServiceUnavailable:
				case HttpStatusCode.GatewayTimeout:
					return true;
				default:
					return false;
			}
		}

		private static TimeSpan? GetRetryAfter(HttpResponseMessage? response)
		{
			if (response == null || (response.StatusCode != HttpStatusCode.TooManyRequests && response.StatusCode != HttpStatusCode.ServiceUnavailable))
			{
				return null;
			}

			RetryConditionHeaderValue? retryAfter = response.Headers.RetryAfter;
			if (retryAfter?.Delta is TimeSpan delta)
			{
				return delta > TimeSpan.Zero ? delta : TimeSpan.Zero;
			}
			if (retryAfter?.Date is DateTimeOffset date)
			{
				TimeSpan untilDate = date - DateTimeOffset.UtcNow;
				return untilDate > TimeSpan.Zero ? untilDate : TimeSpan.Zero;
			}

			return null;
		}

		private static string DescribeException(Exception e)
		{
			string description = $"{e.GetType().Name}: {e.Message}";

			if (e is HttpRequestException httpException)
			{
				description += $" (HttpRequestError={httpException.HttpRequestError}, StatusCode={httpException.StatusCode?.ToString() ?? "<none>"})";
			}

			if (e.InnerException != null)
			{
				description += $" -> {e.InnerException.GetType().Name}: {e.InnerException.Message}";
			}

			return description;
		}

		private static byte[] CreatePutSymbolsPayload(ChunkMetadata[] pdbChunks, string moduleName, string pdbIdentifier, int pdbAge, long pdbSize)
		{
			CbWriter writer = new CbWriter();
			writer.BeginObject();
			
			writer.BeginArray("pdbChunks");
			
			foreach (ChunkMetadata chunkMetadata in pdbChunks)
			{
				writer.WriteBinaryAttachmentValue(chunkMetadata.Hash);
			}
			
			writer.EndArray();
			
			writer.WriteString("moduleName", moduleName);
			writer.WriteString("pdbIdentifier", pdbIdentifier);
			writer.WriteInteger("pdbAge", pdbAge);
			writer.WriteInteger("pdbSize", pdbSize);
							
			writer.EndObject();
		
			byte[] putObjectRequestPayload = writer.ToByteArray();
			return putObjectRequestPayload;
		}

		private static (string pdbGuid, int pdbAge) ExtractModuleInformation(string moduleName, Stream stream)
		{
			string extension = Path.GetExtension(moduleName);
			switch (extension)
			{
				case ".pdb":
					return ExtractModuleInformationPdb(moduleName, stream);
				default:
					throw new NotImplementedException($"Unhandled extension type: {extension}");
			}
		}

		private static (string pdbGuid, int pdbAge) ExtractModuleInformationPdb(string moduleName, Stream stream)
		{
			using BinaryReader reader = new BinaryReader(stream, Encoding.ASCII, leaveOpen: true);

			if (TryParsePortablePdb(reader, out Guid? pdbGuid, out int? pdbAge)
			    || TryParseMsfPdb(reader, out pdbGuid, out pdbAge))
			{
				(string, int) result = (pdbGuid!.Value.ToString("N").ToUpperInvariant(), pdbAge!.Value);
				Logger.LogInformation("Calculated PDB identifier for '{ModuleName}': {PdbGuid}{PdbAge}", moduleName, result.Item1, result.Item2);
				return result;
			}
			
			throw new Exception("Unrecognized PDB format");
		}

		/// <summary>
		/// Calculates the number of blocks required for a length.
		/// </summary>
		/// <param name="length">The length of the content.</param>
		/// <param name="blockSize">The block size.</param>
		/// <returns>The minimum number of blocks of <paramref name="blockSize"/> required to store <paramref name="length"/>.</returns>
		private static int GetBlockCountForLength(int length, int blockSize)
		{
			// Ceiling without floating-point imprecision
			return (length + blockSize - 1) / blockSize;
		}

		/// <summary>
		/// Calculates the padded length of a buffer by rounding its length to the next defined multiple. 
		/// </summary>
		/// <param name="length">The base length.</param>
		/// <param name="multipleOf">The multiple that should be used to calculate the padded length.</param>
		/// <returns>The smallest multiple of <paramref name="multipleOf"/> no less than <paramref name="length"/>.</returns>
		private static int GetPaddedLength(int length, int multipleOf)
		{
			// The smallest multiple no less than the length, without floating-point imprecision
			return ((length + multipleOf - 1) / multipleOf) * multipleOf;
		}

		/// <summary>
		/// Portable PDBs use ECMA-335 documented here:
		/// https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/symbols-portable-pdb
		/// https://github.com/dotnet/runtime/blob/main/docs/design/specs/PortablePdb-Metadata.md
		/// https://ecma-international.org/wp-content/uploads/ECMA-335_6th_edition_june_2012.pdf
		/// </summary>
		/// <param name="reader"></param>
		/// <param name="pdbGuid"></param>
		/// <param name="pdbAge"></param>
		/// <returns></returns>
		private static bool TryParsePortablePdb(BinaryReader reader, out Guid? pdbGuid, out int? pdbAge)
		{
			reader.BaseStream.Seek(0, SeekOrigin.Begin);
			
			pdbGuid = null;
			pdbAge = null;
			
			int signature = reader.ReadInt32();

			// Try to parse as a Portable PDB
			const int PortablePdbSignature = 0x424a5342;
			if (signature != PortablePdbSignature)
			{
				return false;
			}
			
			const int VersionLengthOffset = 12;
			reader.BaseStream.Seek(VersionLengthOffset, SeekOrigin.Begin);
			
			int versionLength = reader.ReadInt32();
			
			int paddedVersionLength = GetPaddedLength(versionLength, sizeof(int));
			int flagsRelativeOffset = paddedVersionLength;
			
			int streamCountRelativeOffset = flagsRelativeOffset + sizeof(short);
			reader.BaseStream.Seek(streamCountRelativeOffset, SeekOrigin.Current);

			short portablePdbStreamCount = reader.ReadInt16();

			for (short i = 0; i < portablePdbStreamCount; ++i)
			{
				int offset = reader.ReadInt32();
				int _ = reader.ReadInt32(); // unused stream size

				const int MaxNameLength = 32;
				byte[] nameBuffer = reader.ReadBytes(MaxNameLength);

				int nameLengthWithNullTerminator = nameBuffer.IndexOf((byte)'\0') + 1;
				int paddedNameLength = GetPaddedLength(nameLengthWithNullTerminator, sizeof(int));

				string name = Encoding.ASCII.GetString(nameBuffer, 0, nameLengthWithNullTerminator - 1);
				reader.BaseStream.Seek(-MaxNameLength + paddedNameLength, SeekOrigin.Current);

				const string PdbStreamName = "#Pdb";

				if (name == PdbStreamName)
				{
					reader.BaseStream.Seek(offset, SeekOrigin.Begin);

					pdbGuid = new Guid(reader.ReadBytes(16));
					
					// Portable PDBs always have an age of 1
					pdbAge = 1;
					return true;
				}
			}

			return false;
		}

		/// <summary>
		/// The MSF PDB format is somewhat documented here: 
		/// https://llvm.org/docs/PDB/MsfFile.html
		/// https://github.com/microsoft/microsoft-pdb
		/// </summary>
		/// <param name="reader"></param>
		/// <param name="pdbGuid"></param>
		/// <param name="pdbAge"></param>
		/// <returns></returns>
		/// <exception cref="Exception"></exception>
		private static bool TryParseMsfPdb(BinaryReader reader, out Guid? pdbGuid, out int? pdbAge)
		{
			reader.BaseStream.Seek(0, SeekOrigin.Begin);
			
			const string MagicHeader = "Microsoft C/C++ MSF 7.00\r\n\u001aDS\0\0\0";
			byte[] magicBytes = reader.ReadBytes(MagicHeader.Length);
			string magicString = Encoding.ASCII.GetString(magicBytes);
			if (!String.Equals(magicString, MagicHeader, StringComparison.OrdinalIgnoreCase))
			{
				pdbGuid = null;
				pdbAge = null;
				return false;
			}

			// parse the super block
			int blockSize = reader.ReadInt32();
			int freeBlockMapIndex = reader.ReadInt32();
			int blockCount = reader.ReadInt32();
			int directoryStreamLength = reader.ReadInt32();
			int _ = reader.ReadInt32();
			int hintBlock = reader.ReadInt32();

			switch (blockSize)
			{
				case 512:
				case 1024:
				case 2048:
				case 4096:
				case 8192:
					break;
				default:
					throw new Exception($"Unsupported block size: {blockSize}");
			}

			if (freeBlockMapIndex != 1 && freeBlockMapIndex != 2)
			{
				throw new Exception("Unexpected free block map index");
			}

			if (blockCount * (long)blockSize != reader.BaseStream.Length)
			{
				throw new Exception($"Unexpected pdb stream length. Expected {blockCount * (long)blockSize}. Got {reader.BaseStream.Length}");
			}

			// build the stream directory
			long streamDirectoryOffset = (long)blockSize * hintBlock;
			reader.BaseStream.Seek(streamDirectoryOffset, SeekOrigin.Begin);
			
			int directoryStreamBlockCount = GetBlockCountForLength(directoryStreamLength, blockSize);
			int[] directoryBlocks = new int[directoryStreamBlockCount];
			for (int i = 0; i < directoryStreamBlockCount; ++i)
			{
				directoryBlocks[i] = reader.ReadInt32();
			}
			
			byte[] streamDirectory = new byte[directoryStreamBlockCount * blockSize];
			int streamDirectoryBufferOffset = 0;

			foreach (int directoryBlock in directoryBlocks)
			{
				reader.BaseStream.Seek((long)blockSize * directoryBlock, SeekOrigin.Begin);
				streamDirectoryBufferOffset += reader.Read(streamDirectory, streamDirectoryBufferOffset, blockSize);
			}
			
			// Read the stream directory (https://llvm.org/docs/PDB/MsfFile.html#the-stream-directory)
			using Stream streamDirectoryStream = new MemoryStream(streamDirectory);
			using BinaryReader streamDirectoryReader = new BinaryReader(streamDirectoryStream);
			int streamCount = streamDirectoryReader.ReadInt32();

			// PDB info is stored at stream index 1, containing the GUID
			const int PdbStreamIndex = 1;
			
			// Debug info is stored at stream index 3, containing the age
			// WARNING: The age is also located in the PDB info stream, but in some unknown circumstances it does not match what we expect, so we use this one instead.
			const int DbiStreamIndex = 3;
			
			// We only need to read the stream lengths up to the index of the last stream that we care about.
			// The lengths are used to calculate the block count for each stream, which can then be used to iterate over the blocks for each stream.
			const int StreamsLengthsToRead = DbiStreamIndex + 1;

			if (streamCount < StreamsLengthsToRead)
			{
				throw new Exception("Not enough streams to read required information");
			}

			int[] streamLengths = new int[StreamsLengthsToRead];

			for (int i = 0; i < streamLengths.Length; ++i)
			{
				streamLengths[i] = streamDirectoryReader.ReadInt32();
			}
			
			// Skip reading the remaining stream lengths
			streamDirectoryReader.BaseStream.Seek((streamCount - StreamsLengthsToRead) * sizeof(int), SeekOrigin.Current);

			// Stream blocks are represented as a 2-dimensional array containing the non-contiguous block indices for each stream index.
			long streamBlocksStartPosition = streamDirectoryReader.BaseStream.Position;

			// Read PDB info
			{
				int streamBlockCount;
				
				// Skip to the blocks for the PDB stream
				for (int i = 0; i < PdbStreamIndex; ++i)
				{
					streamBlockCount = GetBlockCountForLength(streamLengths[i], blockSize);
					streamDirectoryReader.BaseStream.Seek(streamBlockCount * sizeof(int), SeekOrigin.Current);
				}

				int streamLength = streamLengths[PdbStreamIndex];
				streamBlockCount = GetBlockCountForLength(streamLength, blockSize);

				if (streamBlockCount == 0)
				{
					throw new Exception("No blocks found for stream");
				}
				
				// We only care about the first block of the stream, since we're just reading the header
				int firstStreamBlock = streamDirectoryReader.ReadInt32();
				reader.BaseStream.Seek(firstStreamBlock * (long)blockSize, SeekOrigin.Begin);
			
				// Skip to Age location, the Guid immediately follows it
				const int PdbInfoAgeOffset = 8;
				reader.BaseStream.Seek(PdbInfoAgeOffset, SeekOrigin.Current);
				pdbAge = reader.ReadInt32();
				pdbGuid = new Guid(reader.ReadBytes(16));
			}

			// Compiler generated PDBs only contain type information and have no DBI stream,
			// in which case the age from the PDB info stream is the only one available.
			if (streamLengths[DbiStreamIndex] <= 0)
			{
				return true;
			}
			
			streamDirectoryReader.BaseStream.Seek(streamBlocksStartPosition, SeekOrigin.Begin);

			// Read Debug info
			{
				int streamBlockCount;
				
				// Skip to the blocks for the Debug stream
				for (int i = 0; i < DbiStreamIndex; ++i)
				{
					streamBlockCount = GetBlockCountForLength(streamLengths[i], blockSize);
					streamDirectoryReader.BaseStream.Seek(streamBlockCount * sizeof(int), SeekOrigin.Current);
				}

				int streamLength = streamLengths[DbiStreamIndex];
				streamBlockCount = GetBlockCountForLength(streamLength, blockSize);

				if (streamBlockCount == 0)
				{
					throw new Exception("No blocks found for stream");
				}
				
				// We only care about the first block of the stream, since we're just reading the header
				int firstStreamBlock = streamDirectoryReader.ReadInt32();
				reader.BaseStream.Seek(firstStreamBlock * (long)blockSize, SeekOrigin.Begin);

				// Skip to Age location
				const int PdbAgeOffset = 8;
				reader.BaseStream.Seek(PdbAgeOffset, SeekOrigin.Current);
				pdbAge = reader.ReadInt32();
			}

			return true;
		}

		/// <summary>
		/// Output this task out to an XML writer.
		/// </summary>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <summary>
		/// Find all the tags which are used as inputs to this task
		/// </summary>
		/// <returns>The tag names which are read by this task</returns>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			return FindTagNamesFromFilespec(_parameters.Files);
		}

		/// <summary>
		/// Find all the tags which are modified by this task
		/// </summary>
		/// <returns>The tag names which are modified by this task</returns>
		public override IEnumerable<string> FindProducedTagNames()
		{
			yield break;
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

		static class CustomHeaders
		{
			/// <summary>
			/// Session ID used to correlate groups of requests
			/// </summary>
			public const string UnrealSession = "ue-session";
		}
	}
}
