// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using OpenTelemetry.Trace;

namespace EpicGames.Perforce
{
	/// <summary>
	/// Experimental implementation of <see cref="IPerforceConnection"/> which wraps the native C++ API.
	///
	/// Commands queue and run one at a time, in order, on a background thread, and each one starts only once the output of the
	/// one before it has been disposed. <see cref="IsDropped"/> is written by that thread and may be read from any thread.
	/// </summary>
	public sealed class NativePerforceConnection : IPerforceConnection, IPerforceServerVariables, IPerforceConnectionStatus, IDisposable
	{
		const string NativeDll = "EpicGames.Perforce.Native";

		/// <summary>
		/// Variables to send with the next commands, as requested by the caller
		/// </summary>
		readonly PerforceServerVariableScopes _serverVariables = new();

		/// <summary>
		/// Set once the native library turns out not to have the function for setting variables (an older build). Only touched by the thread that runs commands.
		/// </summary>
		bool _serverVariablesUnsupported;

		/// <summary>
		/// Whether the connection to the server was dropped, as of the last command. Only the thread that runs commands sets it, and
		/// only once, so the drop is logged once. Volatile so that other threads, such as a connection pool, read the latest value.
		/// </summary>
		volatile bool _dropped;

		/// <inheritdoc/>
		public bool IsDropped => _dropped;

		/// <summary>
		/// The track handler the native client was created for, or null if it was not asked for track output
		/// </summary>
		volatile Action<PerforceTrack>? _trackHandler;

		/// <inheritdoc/>
		public IDisposable SetServerVariables(IReadOnlyList<KeyValuePair<string, string>> variables) => _serverVariables.Push(variables);

		[StructLayout(LayoutKind.Sequential)]
		class NativeSettings
		{
			[MarshalAs(UnmanagedType.LPStr)]
			public string? ServerAndPort;

			[MarshalAs(UnmanagedType.LPStr)]
			public string? User;

			[MarshalAs(UnmanagedType.LPStr)]
			public string? Password;

			[MarshalAs(UnmanagedType.LPStr)]
			public string? Host;

			[MarshalAs(UnmanagedType.LPStr)]
			public string? Client;

			[MarshalAs(UnmanagedType.LPStr)]
			public string? AppName;

			[MarshalAs(UnmanagedType.LPStr)]
			public string? AppVersion;

		}

		[StructLayout(LayoutKind.Sequential)]
		[SuppressMessage("Compiler", "CA1812", Justification = "Created by the marshaller for the native OnBufferReady callback")]
		class NativeReadBuffer
		{
			public IntPtr Data;
			public int Length;
			public int Count;
			public int MaxLength;
			public int MaxCount;
		};

		[StructLayout(LayoutKind.Sequential)]
		class NativeWriteBuffer
		{
			public IntPtr Data;
			public int MaxLength;
			public int MaxCount;
		};

		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		delegate void OnBufferReadyFn(NativeReadBuffer readBuffer, [In, Out] NativeWriteBuffer writeBuffer);

		[DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
		static extern IntPtr Client_Create(NativeSettings? settings, NativeWriteBuffer writeBuffer, IntPtr onBufferReadyFnPtr);

		// Like Client_Create, but a non-zero track asks the server for performance tracking output on every command. Missing from native libraries built before track support.
		[DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
		static extern IntPtr Client_CreateWithTrack(NativeSettings? settings, int track, NativeWriteBuffer writeBuffer, IntPtr onBufferReadyFnPtr);

		// The command name is passed as null terminated UTF-8, like the arguments, so no marshalling is left to fail once the variables are set
		[DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
		static extern void Client_Command(IntPtr client, byte[] command, int numArgs, IntPtr[] args, byte[]? inputData, int inputLength, byte[]? promptResponse, bool interceptIo);

		// Name and value are null terminated UTF-8, like the command arguments
		[DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
		static extern void Client_SetVar(IntPtr client, byte[] name, byte[] value);

		static byte[] ToNullTerminatedUtf8(string text)
		{
			byte[] data = new byte[Encoding.UTF8.GetByteCount(text) + 1];
			Encoding.UTF8.GetBytes(text, data);
			return data;
		}

		[DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
		static extern void Client_CancelCommand(IntPtr client);

		// Non-zero once the connection to the server was dropped, after which every command on it fails
		[DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
		static extern int Client_IsDropped(IntPtr client);

		[DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
		static extern void Client_Destroy(IntPtr client);

		/// <summary>
		/// A buffer used for native code to stream data into
		/// </summary>
		class PinnedBuffer : IDisposable
		{
			static readonly byte[] s_guardBytes = [.. Enumerable.Repeat<byte>(0xfd, 16)];

			public byte[] AllocatedData { get; private set; }
			public Memory<byte> Data { get; private set; }
			public GCHandle Handle { get; private set; }
			public IntPtr BasePtr { get; private set; }
			public int MaxLength => Data.Length;

			public PinnedBuffer(int maxLength)
			{
				AllocatedData = null!;
				AllocateBuffer(maxLength);
			}

			void AllocateBuffer(int maxLength)
			{
				AllocatedData = new byte[maxLength + (s_guardBytes.Length * 2)];
				Data = AllocatedData.AsMemory(s_guardBytes.Length, maxLength);
				Handle = GCHandle.Alloc(AllocatedData, GCHandleType.Pinned);
				BasePtr = Handle.AddrOfPinnedObject() + s_guardBytes.Length;

				s_guardBytes.AsSpan().CopyTo(AllocatedData);
				s_guardBytes.AsSpan().CopyTo(AllocatedData.AsSpan(AllocatedData.Length - s_guardBytes.Length));
			}

			public void CheckGuardBytes()
			{
				if (!AllocatedData.AsSpan(0, s_guardBytes.Length).SequenceEqual(s_guardBytes))
				{
					throw new InvalidOperationException("Guard bytes corrupted at start of memory region");
				}
				if (!AllocatedData.AsSpan(AllocatedData.Length - s_guardBytes.Length).SequenceEqual(s_guardBytes))
				{
					throw new InvalidOperationException("Guard bytes corrupted at end of memory region");
				}
			}

			public void Resize(int maxLength)
			{
				byte[] oldData = AllocatedData;
				Handle.Free();

				AllocateBuffer(maxLength);

				oldData.CopyTo(AllocatedData, 0);
			}

			public void Dispose()
			{
				Handle.Free();
			}
		}

		/// <summary>
		/// Response object for a request
		/// </summary>
		class Response : IPerforceOutput, IPerforceTrackSink
		{
			readonly NativePerforceConnection _outer;
			readonly IPerforceTrackSink? _trackSink;

			bool IPerforceTrackSink.IsTracking => _trackSink != null;
			void IPerforceTrackSink.AddTrackText(string text) => _trackSink?.AddTrackText(text);
			void IPerforceTrackSink.CompleteTrack() => _trackSink?.CompleteTrack();

			PinnedBuffer? _buffer;
			int _bufferPos;
			int _bufferLen;

			PinnedBuffer? _nextBuffer;
			int _nextBufferPos;
			int _nextBufferLen;

			CancellationTokenRegistration _cancelRegistration;
			bool _cancelRegistered;

			public Channel<(PinnedBuffer Buffer, int Length)> ReadBuffers = Channel.CreateUnbounded<(PinnedBuffer, int)>();

			public ReadOnlyMemory<byte> Data => (_buffer == null) ? ReadOnlyMemory<byte>.Empty : _buffer.Data.Slice(_bufferPos, _bufferLen - _bufferPos);

			public Response(NativePerforceConnection outer, IPerforceTrackSink? trackSink = null)
			{
				_outer = outer;
				_trackSink = trackSink;
			}

			public async ValueTask DisposeAsync()
			{
				_cancelRegistration.Dispose();

				if (_buffer != null)
				{
					_outer._writeBuffers.Add(_buffer);
				}
				if (_nextBuffer != null)
				{
					_outer._writeBuffers.Add(_nextBuffer);
				}

				while (await ReadBuffers.Reader.WaitToReadAsync())
				{
					(PinnedBuffer, int) buffer;
					if (ReadBuffers.Reader.TryRead(out buffer))
					{
						_outer._writeBuffers.Add(buffer.Item1);
					}
				}

				_outer._responseCompleteEvent.Set();
			}

			async Task<(PinnedBuffer?, int)> GetNextReadBufferAsync(CancellationToken token = default)
			{
				for (; ; )
				{
					if (!await ReadBuffers.Reader.WaitToReadAsync(token))
					{
						return (null, 0);
					}

					(PinnedBuffer, int) pair;
					if (ReadBuffers.Reader.TryRead(out pair))
					{
						return pair;
					}
				}
			}

			public async Task<bool> ReadAsync(CancellationToken token)
			{
				if (!_cancelRegistered && token.CanBeCanceled)
				{
					_cancelRegistered = true;
					IntPtr clientPtr = _outer._client;
					_cancelRegistration = token.Register(() => Client_CancelCommand(clientPtr));
				}

				// If we don't have any data yet, wait until a read completes
				if (_buffer == null)
				{
					(_buffer, _bufferLen) = await GetNextReadBufferAsync(token);
					return _buffer != null;
				}

				// If we've used up all the data in the buffer, return it to the write list and move to the next one.
				int originalBufferLen = _bufferLen - _nextBufferPos;
				if (_bufferPos >= originalBufferLen)
				{
					_outer._writeBuffers.TryAdd(_buffer!);

					_buffer = _nextBuffer;
					_bufferPos -= originalBufferLen;
					_bufferLen = _nextBufferLen;

					_nextBuffer = null;
					_nextBufferPos = 0;
					_nextBufferLen = 0;

					return true;
				}

				// Ensure there's some space in the current buffer. In order to handle cases where we want to read data straddling both buffers, copy 16k chunks
				// back to the first buffer until we can read entirely from the second buffer.
				int maxAppend = _buffer.MaxLength - _bufferLen;
				if (maxAppend == 0)
				{
					if (_bufferPos > 0)
					{
						_buffer.Data.Slice(_bufferPos, _bufferLen - _bufferPos).CopyTo(_buffer.Data);
						_bufferLen -= _bufferPos;
						_bufferPos = 0;
					}
					else
					{
						_buffer.Resize(_buffer.MaxLength + 16384);
					}
					maxAppend = _buffer.MaxLength - _bufferLen;
				}

				// Read the next buffer
				if (_nextBuffer == null)
				{
					(_nextBuffer, _nextBufferLen) = await GetNextReadBufferAsync(token);
					if (_nextBuffer == null)
					{
						return false;
					}
				}

				// Try to copy some data from the next buffer
				int copyLen = Math.Min(_nextBufferLen - _nextBufferPos, Math.Min(maxAppend, 16384));
				_nextBuffer.Data.Slice(_nextBufferPos, copyLen).CopyTo(_buffer.Data.Slice(_bufferLen));
				_bufferLen += copyLen;
				_nextBufferPos += copyLen;

				// If we've read everything from the next buffer, return it to the write list
				if (_nextBufferPos == _nextBufferLen)
				{
					_outer._writeBuffers.Add(_nextBuffer, token);

					_nextBuffer = null;
					_nextBufferPos = 0;
					_nextBufferLen = 0;
				}

				return true;
			}

			public void Discard(int numBytes)
			{
				// Update the read position
				_bufferPos += numBytes;
				Debug.Assert(_bufferPos <= _bufferLen);
			}
		}

		static int s_nextUniqueId;

		IntPtr _client;
		readonly int _uniqueId;
		readonly PinnedBuffer[] _buffers;
		readonly OnBufferReadyFn _onBufferReadyInst;
		readonly IntPtr _onBufferReadyFnPtr;
		Thread? _backgroundThread;
		readonly BlockingCollection<(Action, Response)?> _requests = [];
		readonly BlockingCollection<PinnedBuffer> _writeBuffers = [];
		Response? _currentResponse;
		readonly ManualResetEvent _responseCompleteEvent;
		readonly Stopwatch _stallTimer = new();
		readonly HangMonitor _hangMonitor;
		long _commandOutputBytes;
		bool _disposed;

		/// <inheritdoc/>
		public IPerforceSettings Settings { get; }

		/// <inheritdoc/>
		public ILogger Logger { get; set; }

		/// <inheritdoc/>
		public Tracer Tracer { get; set; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="settings">Settings for the connection</param>
		/// <param name="logger">Logger for messages</param>
		/// <param name="tracer">Tracer</param>
		public NativePerforceConnection(IPerforceSettings settings, ILogger logger, Tracer? tracer = null)
			: this(settings, 2, 128 * 1024, logger, tracer)
		{
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="settings">Settings for the connection</param>
		/// <param name="bufferCount">Number of buffers to create for streaming response data</param>
		/// <param name="bufferSize">Size of each buffer</param>
		/// <param name="logger">Logger for messages</param>
		/// <param name="tracer">Tracer</param> 
		public NativePerforceConnection(IPerforceSettings settings, int bufferCount, int bufferSize, ILogger logger, Tracer? tracer = null)
		{
			Settings = settings;
			Logger = logger;
			Tracer = tracer ?? PerforceConnection.DefaultTracer;

			_uniqueId = Interlocked.Increment(ref s_nextUniqueId);

			ILogger hangLogger = settings.EnableHangMonitor ? logger : NullLogger.Instance;
			_hangMonitor = new HangMonitor(TimeSpan.FromMinutes(1.0), $"Perforce connection ({_uniqueId})", hangLogger);

			_buffers = new PinnedBuffer[bufferCount];
			for (int idx = 0; idx < bufferCount; idx++)
			{
				_buffers[idx] = new PinnedBuffer(bufferSize);
				_writeBuffers.TryAdd(_buffers[idx]);
			}

			_onBufferReadyInst = new OnBufferReadyFn(OnBufferReady);
			_onBufferReadyFnPtr = Marshal.GetFunctionPointerForDelegate(_onBufferReadyInst);

			_responseCompleteEvent = new ManualResetEvent(false);

			_backgroundThread = new Thread(BackgroundThreadProc);
			_backgroundThread.IsBackground = true;
			_backgroundThread.Start();

			logger.LogTrace("Created Perforce connection {ConnectionId} (server: {ServerAndPort}, user: {UserName}, client: {ClientName})", _uniqueId, settings.ServerAndPort, settings.UserName, settings.ClientName);
		}

		/// <summary>
		/// Create an instance of the native client
		/// </summary>
		public static async Task<NativePerforceConnection> CreateAsync(IPerforceSettings settings, ILogger logger, Tracer? tracer = null)
		{
			NativePerforceConnection? connection = null;
			try
			{
				connection = new NativePerforceConnection(settings, logger, tracer);
				await connection.ConnectAsync();
				return connection;
			}
			catch
			{
				connection?.Dispose();
				throw;
			}
		}

		/// <summary>
		/// Check whether the native client is supported on the current platform
		/// </summary>
		/// <returns></returns>
		public static bool IsSupported()
		{
			if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
			{
				return RuntimeInformation.OSArchitecture != Architecture.Arm64;
			}
			else if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				return RuntimeInformation.OSArchitecture != Architecture.Arm64;
			}
			else if (RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
			{
				return RuntimeInformation.OSArchitecture != Architecture.Arm64;
			}
			return false;
		}

		void GetNextWriteBuffer(NativeWriteBuffer nativeWriteBuffer, int minSize)
		{
			_stallTimer.Start();
			_hangMonitor.Tick();

			PinnedBuffer buffer = _writeBuffers.Take();
			if (buffer.MaxLength < minSize)
			{
				buffer.Resize(minSize);
			}

			nativeWriteBuffer.Data = buffer.BasePtr;
			nativeWriteBuffer.MaxLength = buffer.Data.Length;
			nativeWriteBuffer.MaxCount = Int32.MaxValue;

			_hangMonitor.Tick();
			_stallTimer.Stop();
		}

		/// <summary>
		/// Finalizer
		/// </summary>
		~NativePerforceConnection()
		{
			Dispose(false);
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		/// <inheritdoc/>
		void Dispose(bool disposing)
		{
			if (disposing && !_disposed)
			{
				using IDisposable scope = _hangMonitor.Start("Disposing");

				Logger.LogTrace("Disposing Perforce connection {ConnectionId}", _uniqueId);

				if (_backgroundThread != null)
				{
					_requests.Add(null);
					_requests.CompleteAdding();

					_backgroundThread.Join();
					_backgroundThread = null!;
				}

				_requests.Dispose();
			}

			if (_client != IntPtr.Zero)
			{
				Client_Destroy(_client);
				_client = IntPtr.Zero;
			}

			if (disposing && !_disposed)
			{
				using IDisposable scope = _hangMonitor.Start("Disposing");

				_writeBuffers.Dispose();

				_responseCompleteEvent.Dispose();

				foreach (PinnedBuffer pinnedBuffer in _buffers)
				{
					pinnedBuffer.Dispose();
				}

				_hangMonitor.Dispose();
				_disposed = true;
			}
		}

		/// <summary>
		/// Gets the amount of time stalled waiting for an output buffer in the last command
		/// </summary>
		public TimeSpan StallTime => _stallTimer.Elapsed;

		/// <summary>
		/// Initializes the connection, throwing an error on failure
		/// </summary>
		private async Task ConnectAsync()
		{
			PerforceError? error = await TryConnectAsync();
			if (error != null)
			{
				throw new PerforceException(error);
			}
		}

		/// <summary>
		/// Tries to initialize the connection
		/// </summary>
		/// <returns>Error returned when attempting to connect</returns>
		private async Task<PerforceError?> TryConnectAsync()
		{
			await using Response response = new(this);

			NativeSettings? nativeSettings = null;
			if (Settings != null)
			{
				nativeSettings = new NativeSettings();
				nativeSettings.ServerAndPort = Settings.ServerAndPort;
				nativeSettings.User = Settings.UserName;
				nativeSettings.Password = Settings.Password;
				nativeSettings.Host = Settings.HostName;
				nativeSettings.Client = Settings.ClientName;
				nativeSettings.AppName = Settings.AppName;
				nativeSettings.AppVersion = Settings.AppVersion;
			}

			// Read once: the client asks the server for track output for its whole life, so commands must follow this decision
			// even if the setting is changed later
			Action<PerforceTrack>? trackHandler = (Settings as IPerforceTrackSettings)?.TrackHandler;
			_trackHandler = trackHandler;

			_requests.Add((() =>
			{
				NativeWriteBuffer writeBuffer = new();
				GetNextWriteBuffer(writeBuffer, 1);
				if (trackHandler == null)
				{
					_client = Client_Create(nativeSettings, writeBuffer, _onBufferReadyFnPtr);
				}
				else
				{
					try
					{
						_client = Client_CreateWithTrack(nativeSettings, 1, writeBuffer, _onBufferReadyFnPtr);
					}
					catch (EntryPointNotFoundException)
					{
						// A native library built before track support cannot ask the server for track output. Connect without, and drop the
						// handler so commands are not treated as tracked (nothing would arrive, and plain text commands would be refused for no reason).
						_trackHandler = null;
						Logger.LogWarning("The native Perforce library does not support track output; the track handler will not be called.");
						_client = Client_Create(nativeSettings, writeBuffer, _onBufferReadyFnPtr);
					}
				}
			}, response));

			List<PerforceResponse> records = await ((IPerforceOutput)response).ReadResponsesAsync(null, default);
			if (records.Count != 1)
			{
				throw new PerforceException("Expected at least one record to be returned from Init() call.");
			}

			PerforceError? error = records[0].Error;
			if (error == null)
			{
				throw new PerforceException("Unexpected response from init call");
			}
			if (error.Severity != PerforceSeverityCode.Empty)
			{
				return error;
			}
			return null;
		}

		/// <summary>
		/// Background thread which sequences requests on a single thread. The Perforce API isn't async aware, but is primarily
		/// I/O bound, so this thread will mostly be idle. All processing C#-side is done using async tasks, whereas this thread
		/// blocks.
		/// </summary>
		void BackgroundThreadProc()
		{
			for (; ; )
			{
				try
				{
					(Action Action, Response Response)? request = _requests.Take();
					if (request == null)
					{
						break;
					}

					_currentResponse = request.Value.Response;
					_responseCompleteEvent.Reset();

					_stallTimer.Reset();
					request.Value.Action();

					_currentResponse.ReadBuffers.Writer.TryComplete();
					_responseCompleteEvent.WaitOne();

					_currentResponse = null;
				}
				catch (Exception ex)
				{
					Logger.LogError(ex, "Exception while processing Perforce commands: {Message}", ex.Message);
					throw;
				}
			}
		}

		/// <summary>
		/// Callback for switching buffers
		/// </summary>
		/// <param name="readBuffer">The complete buffer</param>
		/// <param name="writeBuffer">Receives information about the next buffer to write to</param>
		void OnBufferReady(NativeReadBuffer readBuffer, [In, Out] NativeWriteBuffer writeBuffer)
		{
			PinnedBuffer buffer = _buffers.First(x => x.BasePtr == readBuffer.Data);
			buffer.CheckGuardBytes();

			_commandOutputBytes += readBuffer.Length;

			_currentResponse!.ReadBuffers.Writer.TryWrite((buffer, readBuffer.Length)); // Unbounded; will always succeed

			int nextWriteSize = 0;
			if (readBuffer.Length == 0)
			{
				nextWriteSize = readBuffer.MaxLength * 2;
			}

			GetNextWriteBuffer(writeBuffer, nextWriteSize);
		}

		/// <inheritdoc/>
		public IPerforceOutput Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
		{
			byte[]? specData = null;
			if (inputData != null)
			{
				specData = Encoding.UTF8.GetBytes(FormatSpec(inputData));
			}

			List<string> allArguments = [.. arguments];
			if (fileArguments != null)
			{
				allArguments.AddRange(fileArguments);
			}

			// Only collects track output if the settings asked for it, in which case the native client was created asking the server for it
			Action<PerforceTrack>? trackHandler = _trackHandler;
			IPerforceTrackSink? trackSink = null;
			if (trackHandler != null)
			{
				if (PerforceTrackCollector.SupportsTracking(command, arguments))
				{
					trackSink = new PerforceTrackCollector(trackHandler, command, Logger);
				}
				else if (PerforceTrackCollector.ReturnsPlainText(command, arguments))
				{
					// The server's track text would be mixed into the command's own text, so this cannot be run on this connection
					throw new NotSupportedException($"'{command}' returns plain text and cannot be run on a native connection that has a track handler. Use a connection without one.");
				}
				else
				{
					// The server sends track text for every command on this connection; commands that are not tracked drop it
					trackSink = PerforceTrackCollector.CreateDiscard(command, Logger);
				}
			}
			Response response = new(this, trackSink);
			IReadOnlyList<KeyValuePair<string, string>> serverVariables = _serverVariables.Current;
			_requests.Add((() => ExecCommand(command, allArguments, specData, promptResponse, interceptIo, serverVariables), response));
			return response;
		}

		private void ApplyServerVariables(IReadOnlyList<KeyValuePair<string, string>> wanted)
		{
			if (_serverVariablesUnsupported)
			{
				return;
			}

			// The native client drops its variables once a command has run, so they are set again before every command. That also means
			// nothing carries over to commands that run after the scope that requested them has ended.
			foreach (KeyValuePair<string, string> variable in wanted)
			{
				try
				{
					Client_SetVar(_client, ToNullTerminatedUtf8(variable.Key), ToNullTerminatedUtf8(variable.Value));
				}
				catch (EntryPointNotFoundException)
				{
					// An older native library without this function: the commands run without the variables, which a caller that
					// depends on them has to detect from the results.
					_serverVariablesUnsupported = true;
					Logger.LogWarning("The native Perforce library does not support server variables; '{Name}' was not sent.", variable.Key);
					return;
				}
			}
		}

		private void ExecCommand(string command, List<string> args, byte[]? inputData, string? promptResponse, bool interceptIo, IReadOnlyList<KeyValuePair<string, string>> serverVariables)
		{
			StringBuilder argList = new();
			for (int idx = 0; idx < args.Count; idx++)
			{
				CommandLineArguments.Append(argList, args[idx]);
				if (argList.Length > 512)
				{
					argList.Append($" {{+{args.Count - idx - 1} more}}");
					break;
				}
			}

			Stopwatch timer = Stopwatch.StartNew();
			double traceStartMs = PerfTrace.NowMs;
			_commandOutputBytes = 0;
			Logger.LogTrace("Conn {ConnectionId}: {Command} {Args}", _uniqueId, command, argList.ToString());

			using IDisposable scope = command.Equals("sync", StringComparison.OrdinalIgnoreCase)
				? _hangMonitor.StartQuietOperation($"{command} {argList}", TimeSpan.FromMinutes(5.0))
				: _hangMonitor.Start($"{command} {argList}");
			long initialAllocatedSize = GetAllocatedSize();

			byte[] commandBytes = ToNullTerminatedUtf8(command);
			List<IntPtr> nativeArgs = [];
			try
			{
				foreach (string arg in args)
				{
					byte[] data = Encoding.UTF8.GetBytes(arg);
					Array.Resize(ref data, data.Length + 1);
					IntPtr nativeArg = Marshal.AllocHGlobal(data.Length);
					Marshal.Copy(data, 0, nativeArg, data.Length);
					nativeArgs.Add(nativeArg);
				}

				byte[]? promptResponseBytes = null;
				if (promptResponse != null)
				{
					promptResponseBytes = new byte[Encoding.UTF8.GetByteCount(promptResponse) + 1];
					Encoding.UTF8.GetBytes(promptResponse, promptResponseBytes);
				}

				try
				{
					// Only now, after everything that can fail while preparing the command: the native client keeps the variables until a command
					// has run, so setting them earlier could leave them behind for the next command
					ApplyServerVariables(serverVariables);
					Client_Command(_client, commandBytes, nativeArgs.Count, [.. nativeArgs], inputData, inputData?.Length ?? 0, promptResponseBytes, interceptIo);

					// Before the output is completed, so a caller which has read all of it, or disposed it, sees the new state
					if (!_dropped && Client_IsDropped(_client) != 0)
					{
						_dropped = true;
						Logger.LogDebug("Conn {ConnectionId}: Connection to the server was dropped during {Command}", _uniqueId, command);
					}
				}
				catch (Exception ex)
				{
					Logger.LogError(ex, "Exception while executing command {Command} {Args}: {Message}", command, argList.ToString(), ex.Message);
					throw;
				}
			}
			finally
			{
				for (int idx = 0; idx < nativeArgs.Count; idx++)
				{
					Marshal.FreeHGlobal(nativeArgs[idx]);
				}
			}

			const long WarnSize = 16 * 1024 * 1024;

			long allocatedSize = GetAllocatedSize();
			if (allocatedSize > initialAllocatedSize && allocatedSize > WarnSize)
			{
				Logger.LogTrace("Native P4 connection allocation increased {InitialAllocatedSize} -> {AllocatedSize} ({Command} {Args})", initialAllocatedSize, allocatedSize, command, argList.ToString());
			}

			Logger.LogTrace("Conn {ConnectionId}: Request completed in {Time}ms", _uniqueId, timer.ElapsedMilliseconds);

			// Native-side view of the command: time inside the Perforce API, how much of it was spent waiting for the managed side
			// to hand back an output buffer (stall), and the size of the tagged output it produced.
			if (PerfTrace.IsEnabled)
			{
				PerfTrace.Write("p4native",
					("conn", _uniqueId),
					("cmd", command),
					("nargs", args.Count),
					("args", argList.Length > 200 ? argList.ToString(0, 200) : argList.ToString()),
					("start", Math.Round(traceStartMs, 3)),
					("ms", Math.Round(timer.Elapsed.TotalMilliseconds, 3)),
					("stall_ms", Math.Round(_stallTimer.Elapsed.TotalMilliseconds, 3)),
					("out_bytes", _commandOutputBytes));
			}
		}

		long GetAllocatedSize()
		{
			long allocatedSize = 0;
			foreach (PinnedBuffer buffer in _buffers)
			{
				allocatedSize += buffer.MaxLength;
			}
			return allocatedSize;
		}

		/// <summary>
		/// Converts a Python marshalled data blob to a spec definition
		/// </summary>
		static string FormatSpec(byte[] inputData)
		{
			int pos = 0;

			List<KeyValuePair<Utf8String, PerforceValue>> rows = [];
			if (!PerforceOutput.ParseRecord(inputData, ref pos, rows))
			{
				throw new PerforceException("Unable to parse input data as record");
			}
			if (pos != inputData.Length)
			{
				throw new PerforceException("Garbage after end of spec data");
			}

			StringBuilder result = new();
			foreach ((Utf8String key, PerforceValue value) in rows)
			{
				string[] valueLines = value.ToString().Split('\n');
				if (valueLines.Length == 1)
				{
					result.AppendLine($"{key}: {valueLines[0]}");
				}
				else
				{
					result.AppendLine($"{key}:");
					foreach (string valueLine in valueLines)
					{
						result.AppendLine($"\t{valueLine}");
					}
				}
				result.AppendLine();
			}

			return result.ToString();
		}

		/// <inheritdoc/>
		public PerforceRecord CreateRecord(List<KeyValuePair<string, object>> fields) => PerforceRecord.FromFields(fields, false);
	}
}
