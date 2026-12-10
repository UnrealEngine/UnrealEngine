// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Diagnostics.Metrics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Core;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Common.Implementation
{
	public interface IBufferedPayload : IDisposable
	{
		Stream GetStream();
		long Length { get; }
	}

	/// <summary>
	/// Streaming request that is streamed into memory
	/// </summary>
	public sealed class MemoryBufferedPayload : IBufferedPayload
	{
		private readonly byte[] _buffer;
		private readonly long _length;
		private readonly bool _pooled;
		private readonly UpDownCounter<long>? _memoryBufferedBytes;
		private bool _disposed;

		/// <summary>
		/// Wraps an already allocated buffer owned by the caller. The buffer is not pooled.
		/// </summary>
		public MemoryBufferedPayload(byte[] source)
		{
			_buffer = source;
			_length = source.LongLength;
			_pooled = false;
		}

		private MemoryBufferedPayload(byte[] pooledBuffer, long length, UpDownCounter<long>? memoryBufferedBytes)
		{
			_buffer = pooledBuffer;
			_length = length;
			_pooled = true;
			_memoryBufferedBytes = memoryBufferedBytes;
			// record the increase in buffered memory; the matching decrease is recorded on dispose
			_memoryBufferedBytes?.Add(length);
		}

		public static async Task<MemoryBufferedPayload> CreateAsync(Tracer tracer, Stream s, long contentLength, UpDownCounter<long>? memoryBufferedBytes, CancellationToken cancellationToken)
		{
			using TelemetrySpan scope = tracer.StartActiveSpan("payload.buffer")
				.SetAttribute("operation.name", "payload.buffer")
				.SetAttribute("bufferType", "Memory")
				.SetAttribute("payload.size", contentLength);

			int length = checked((int)contentLength);
			byte[] buffer = ArrayPool<byte>.Shared.Rent(length);
			try
			{
				await s.ReadExactlyAsync(buffer.AsMemory(0, length), cancellationToken);
			}
			catch (BadHttpRequestException e)
			{
				ArrayPool<byte>.Shared.Return(buffer);
				ClientSendSlowExceptionUtil.MaybeThrowSlowSendException(e);
				throw;
			}
			catch
			{
				ArrayPool<byte>.Shared.Return(buffer);
				throw;
			}

			return new MemoryBufferedPayload(buffer, contentLength, memoryBufferedBytes);
		}

		public void Dispose()
		{
			if (_disposed)
			{
				return;
			}
			_disposed = true;

			if (_pooled)
			{
				_memoryBufferedBytes?.Add(-_length);
				ArrayPool<byte>.Shared.Return(_buffer);
			}
		}

		public Stream GetStream()
		{
			// the rented buffer may be larger than the payload, so only expose the populated slice
			return new ReadOnlyMemoryStream(_buffer.AsMemory(0, (int)_length));
		}

		public long Length => _length;
	}

	/// <summary>
	/// Helper to generate a filesystem buffered payload from a stream 
	/// </summary>
	public sealed class FilesystemBufferedPayloadWriter : IDisposable
	{
		private FileInfo? _tempFile;

		private FilesystemBufferedPayloadWriter(string filesystemRoot, string debugPrefix)
		{
			_tempFile = new FileInfo(Path.Combine(filesystemRoot,$"{debugPrefix}-{Path.GetRandomFileName()}"));
		}

		public void Dispose()
		{
			if (_tempFile is { Exists: true })
			{
				_tempFile.Delete();
			}
		}

		public FilesystemBufferedPayload Done()
		{
			if (_tempFile == null)
			{
				throw new Exception("Writable buffer already closed once");
			}

			FilesystemBufferedPayload payload = new FilesystemBufferedPayload(_tempFile);
			// transfer ownership of the temp file to the filesystem buffered payload
			_tempFile = null;
			return payload;
		}

		public Stream GetWritableStream()
		{
			if (_tempFile == null)
			{
				throw new Exception("Writable buffer was closed when fetching writable stream");
			}

			return _tempFile.OpenWrite();
		}

		public static FilesystemBufferedPayloadWriter Create(string filesystemTempPayloadRoot, string debugPrefix)
		{
			return new FilesystemBufferedPayloadWriter(filesystemTempPayloadRoot, debugPrefix);
		}
	}

	/// <summary>
	/// A streaming request backed by a temporary file on disk
	/// </summary>
	public sealed class FilesystemBufferedPayload : IBufferedPayload
	{
		private readonly FileInfo _tempFile;
		private readonly long _length;

		public FileInfo TempFile => _tempFile;

		internal FilesystemBufferedPayload(FileInfo bufferFile)
		{
			_tempFile = bufferFile;
			_tempFile.Refresh();
			_length = _tempFile.Length;
		}

		public static async Task<FilesystemBufferedPayload> CreateAsync(Tracer tracer, Stream s, string filesystemRoot, string debugPrefix, ILogger logger, CancellationToken cancellationToken)
		{
			FileInfo tempFile = new FileInfo(Path.Combine(filesystemRoot, $"{debugPrefix}-{Path.GetRandomFileName()}"));
			try
			{
				using TelemetrySpan? scope = tracer.StartActiveSpan("payload.buffer")
					.SetAttribute("operation.name", "payload.buffer")
					.SetAttribute("bufferType", "Filesystem");
				FileStream fs = tempFile.OpenWrite();
				Exception? copyFailure = null;
				try
				{
					await s.CopyToAsync(fs, cancellationToken);
				}
				catch (Exception exception)
				{
					copyFailure = exception;
					throw;
				}
				finally
				{
					try
					{
						await fs.DisposeAsync();
					}
					catch (Exception exception) when (copyFailure != null)
					{
						logger.LogWarning(exception, "Failed to close partial payload {Path}", tempFile.FullName);
					}
				}

				return new FilesystemBufferedPayload(tempFile);
			}
			catch
			{
				try
				{
					tempFile.Delete();
				}
				catch (Exception exception)
				{
					logger.LogWarning(exception, "Failed to delete partial payload {Path}", tempFile.FullName);
				}
				throw;
			}
		}

		public void Dispose()
		{
			if (_tempFile.Exists)
			{
				_tempFile.Delete();
			}
		}

		public Stream GetStream()
		{
			return _tempFile.OpenRead();
		}

		public long Length => _length;
	}

	public class BufferedPayloadOptions
	{
		/// <summary>
		/// If the request is smaller then MemoryBufferSize we buffer it in memory rather then as a file
		/// </summary>
		public long MemoryBufferSize { get; set; } = int.MaxValue;

		/// <summary>
		/// The default root to create temporary buffered files under, defaults to %TEMP%/temp-payloads or /tmp/temp-payloads
		/// </summary>
		public string FilesystemTempPayloadRoot { get; set; } = Path.Combine(Path.GetTempPath(), "temp-payloads");
	}

	public class BufferedPayloadFactory
	{
		private readonly IOptionsMonitor<BufferedPayloadOptions> _options;
		private readonly Tracer _tracer;
		private readonly ILogger<BufferedPayloadFactory> _logger;
		private readonly UpDownCounter<long>? _memoryBufferedBytes;

		public BufferedPayloadFactory(IOptionsMonitor<BufferedPayloadOptions> options, Tracer tracer, ILogger<BufferedPayloadFactory> logger, Meter? meter = null)
		{
			_options = options;
			_tracer = tracer;
			_logger = logger;

			// tracks the number of bytes currently buffered in memory across all live MemoryBufferedPayload instances
			_memoryBufferedBytes = meter?.CreateUpDownCounter<long>(
				"jupiter.payload.memory_buffer.bytes",
				unit: "By",
				description: "Total bytes currently held in in-memory buffered payloads");

			Directory.CreateDirectory(options.CurrentValue.FilesystemTempPayloadRoot);
		}

		public Task<IBufferedPayload> CreateFromRequestAsync(HttpRequest request, string debugPrefix, CancellationToken cancellationToken)
		{
			long? contentLength = request.ContentLength;

			if (contentLength == null)
			{
				throw new Exception("Expected content-length on all requests");
			}

			return CreateFromStreamAsync(request.Body, contentLength.Value, debugPrefix, cancellationToken);
		}

		public async Task<IBufferedPayload> CreateFromStreamAsync(Stream s, long contentLength, string debugPrefix, CancellationToken cancellationToken)
		{
			// blob is small enough to fit into memory we just read it as is
			try
			{
				// the pooled buffer is rented with an int length, so the memory path is only valid up to int.MaxValue
				if (contentLength < _options.CurrentValue.MemoryBufferSize && contentLength <= int.MaxValue)
				{
					return await MemoryBufferedPayload.CreateAsync(_tracer, s, contentLength, _memoryBufferedBytes, cancellationToken);
				}
			}
			catch (OutOfMemoryException)
			{
				// if we fail to allocate the memory buffered payload we fallback to backing it on the filesystem
			}

			return await FilesystemBufferedPayload.CreateAsync(_tracer, s, _options.CurrentValue.FilesystemTempPayloadRoot, debugPrefix, _logger, cancellationToken);
		}

		public async Task<IBufferedPayload> CreateFilesystemBufferedPayloadAsync(Stream s, string debugPrefix, CancellationToken cancellationToken)
		{
			return await FilesystemBufferedPayload.CreateAsync(_tracer, s, _options.CurrentValue.FilesystemTempPayloadRoot, debugPrefix, _logger, cancellationToken);
		}

		public FilesystemBufferedPayloadWriter CreateFilesystemBufferedPayloadWriter(string debugPrefix)
		{
			return FilesystemBufferedPayloadWriter.Create(_options.CurrentValue.FilesystemTempPayloadRoot, debugPrefix);
		}
	}
}
