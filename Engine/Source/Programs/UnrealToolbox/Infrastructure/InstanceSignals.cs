// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Net.Sockets;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Sends a signal, such as "run the queued commands", from another Toolbox process to the running instance.
	/// Windows uses a named event. Linux and macOS have no named events, so the signal name is written to the Unix domain
	/// socket that <see cref="InstanceSignalReceiver"/> listens on.
	/// </summary>
	sealed class InstanceSignal : IDisposable
	{
		static readonly HashSet<string> s_undelivered = new HashSet<string>(StringComparer.Ordinal);
		static readonly TimeSpan s_retryInterval = TimeSpan.FromMilliseconds(250);

		readonly string _name;
		readonly EventWaitHandle? _namedEvent;
		readonly FileReference? _socketFile;

		InstanceSignal(string name, EventWaitHandle? namedEvent, FileReference? socketFile)
		{
			_name = name;
			_namedEvent = namedEvent;
			_socketFile = socketFile;
		}

		/// <summary>
		/// Creates the signal for this platform. macOS also delivers links to the running app as Apple Events, but -Close, -Refresh,
		/// a second launch opening Tools and URLs passed on the command line need the socket there too.
		/// </summary>
		public static InstanceSignal Create(string name, bool isWindows, FileReference socketFile)
		{
			if (isWindows)
			{
				return new InstanceSignal(name, new EventWaitHandle(false, EventResetMode.AutoReset, name), null);
			}
			return new InstanceSignal(name, null, socketFile);
		}

		public void Set()
		{
			if (_namedEvent != null)
			{
				_namedEvent.Set();
			}
			else if (_socketFile != null && !InstanceSignalReceiver.TrySend(_socketFile, _name))
			{
				lock (s_undelivered)
				{
					s_undelivered.Add(_name);
				}
			}
		}

		/// <summary>
		/// Returns and clears the names of signals no instance was listening for. A named event stays set until an instance opens it,
		/// so on Windows the process that set one handles it itself if it becomes the running instance. Replaying these does the same.
		/// </summary>
		public static IReadOnlyList<string> TakeUndelivered()
		{
			lock (s_undelivered)
			{
				string[] names = s_undelivered.ToArray();
				s_undelivered.Clear();
				return names;
			}
		}

		/// <summary>
		/// Keeps sending the signals no instance was listening for until they get through or the timeout passes, and returns whether
		/// all of them did. Call this when another instance holds the single-instance mutex: on Linux and macOS it only listens once
		/// it has started, where a named event would wait for it.
		/// </summary>
		public static bool RetryUndelivered(FileReference socketFile, TimeSpan timeout)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			List<string> pending = TakeUndelivered().ToList();
			while (pending.Count > 0)
			{
				pending.RemoveAll(name => InstanceSignalReceiver.TrySend(socketFile, name));
				if (pending.Count == 0 || stopwatch.Elapsed >= timeout)
				{
					break;
				}
				Thread.Sleep(s_retryInterval);
			}
			return pending.Count == 0;
		}

		public void Dispose()
		{
			_namedEvent?.Dispose();
		}
	}

	/// <summary>
	/// The running instance's side of <see cref="InstanceSignal"/>. Windows opens the same named events. Linux and macOS create
	/// local events and set one whenever another process writes its name to a Unix domain socket in the data directory.
	/// </summary>
	sealed class InstanceSignalReceiver : IDisposable
	{
		const int MaxSignalNameLength = 128;
		static readonly TimeSpan s_receiveTimeout = TimeSpan.FromSeconds(1);
		static readonly TimeSpan s_connectTimeout = TimeSpan.FromSeconds(1);

		readonly Dictionary<string, EventWaitHandle> _events = new Dictionary<string, EventWaitHandle>(StringComparer.Ordinal);
		readonly ILogger _logger;
		readonly FileReference? _socketFile;
		readonly CancellationTokenSource _stopListening = new CancellationTokenSource();
		Socket? _listener;
		Task? _listenTask;

		public InstanceSignalReceiver(IEnumerable<string> names, bool isWindows, FileReference socketFile, ILogger logger)
		{
			_logger = logger;
			foreach (string name in names)
			{
				_events.Add(name, isWindows ? new EventWaitHandle(false, EventResetMode.AutoReset, name) : new AutoResetEvent(false));
			}
			if (!isWindows)
			{
				_socketFile = socketFile;
				StartListening(socketFile);
			}
		}

		public EventWaitHandle this[string name] => _events[name];

		/// <summary>
		/// Sets the signals with these names, ignoring any this instance does not handle.
		/// </summary>
		public void Set(IEnumerable<string> names)
		{
			foreach (string name in names)
			{
				if (_events.TryGetValue(name, out EventWaitHandle? signal))
				{
					signal.Set();
				}
			}
		}

		/// <summary>
		/// Whether other processes can reach this instance through the socket.
		/// </summary>
		public bool IsListening => _listener != null;

		void StartListening(FileReference socketFile)
		{
			Socket listener = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
			try
			{
				DirectoryReference.CreateDirectory(socketFile.Directory);
				// This process holds the single-instance mutex, so a socket file already here was left by an instance that exited without removing it.
				File.Delete(socketFile.FullName);
				listener.Bind(new UnixDomainSocketEndPoint(socketFile.FullName));
				if (!OperatingSystem.IsWindows())
				{
					File.SetUnixFileMode(socketFile.FullName, UnixFileMode.UserRead | UnixFileMode.UserWrite);
				}
				listener.Listen(8);
			}
			catch (Exception ex) when (ex is SocketException or IOException or UnauthorizedAccessException or ArgumentException)
			{
				listener.Dispose();
				_logger.LogWarning(ex, "Unable to listen on {SocketFile}, so links and other Toolbox launches cannot reach this instance.", socketFile);
				return;
			}

			_listener = listener;
			_listenTask = Task.Run(() => ListenAsync(listener, _stopListening.Token));
		}

		// Async socket calls, unlike blocking ones, can be canceled on every Unix platform. Closing the listener does not wake a
		// blocked Accept on macOS.
		async Task ListenAsync(Socket listener, CancellationToken cancellationToken)
		{
			byte[] buffer = new byte[MaxSignalNameLength + 1];
			for (; ; )
			{
				Socket client;
				try
				{
					client = await listener.AcceptAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					return;
				}
				catch (Exception ex) when (ex is SocketException or ObjectDisposedException)
				{
					_logger.LogWarning(ex, "Stopped listening for signals from other Toolbox processes.");
					return;
				}

				using (client)
				{
					string? name = await ReadSignalNameAsync(client, buffer, cancellationToken);
					if (name != null && _events.TryGetValue(name, out EventWaitHandle? signal))
					{
						_logger.LogInformation("Received {Signal} from another Toolbox process", name);
						signal.Set();
					}
					else
					{
						_logger.LogDebug("Ignoring an unrecognized signal from another Toolbox process.");
					}
				}
			}
		}

		// Returns null for anything but a complete signal name. A client that disconnects or stalls only affects its own connection.
		static async Task<string?> ReadSignalNameAsync(Socket client, byte[] buffer, CancellationToken cancellationToken)
		{
			using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeout.CancelAfter(s_receiveTimeout);
			int length = 0;
			try
			{
				while (length < buffer.Length)
				{
					int read = await client.ReceiveAsync(buffer.AsMemory(length), SocketFlags.None, timeout.Token);
					if (read == 0)
					{
						break;
					}
					length += read;

					int newline = Array.IndexOf(buffer, (byte)'\n', 0, length);
					if (newline >= 0)
					{
						return Encoding.UTF8.GetString(buffer, 0, newline);
					}
				}
			}
			catch (Exception ex) when (ex is SocketException or OperationCanceledException or ObjectDisposedException)
			{
			}
			return null;
		}

		/// <summary>
		/// Writes a signal name to the running instance's socket. Returns false when no instance is listening,
		/// which is the usual case for the process that is about to become the running instance.
		/// </summary>
		internal static bool TrySend(FileReference socketFile, string name)
		{
			using Socket socket = new Socket(AddressFamily.Unix, SocketType.Stream, ProtocolType.Unspecified);
			using CancellationTokenSource timeout = new CancellationTokenSource(s_connectTimeout);
			try
			{
				// A blocking connect waits indefinitely once the instance's accept queue is full, such as while it is stopped in a debugger.
				socket.ConnectAsync(new UnixDomainSocketEndPoint(socketFile.FullName), timeout.Token).AsTask().GetAwaiter().GetResult();
				byte[] message = Encoding.UTF8.GetBytes(name + "\n");
				return socket.Send(message) == message.Length;
			}
			catch (Exception ex) when (ex is SocketException or ArgumentException or OperationCanceledException)
			{
				return false;
			}
		}

		public void Dispose()
		{
			if (_listener != null)
			{
				// Stop the loop before disposing the events it sets.
				_stopListening.Cancel();
				_listenTask?.Wait();
				_listener.Dispose();
				_listener = null;
				try
				{
					File.Delete(_socketFile!.FullName);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					_logger.LogDebug(ex, "Unable to delete {SocketFile}", _socketFile);
				}
			}
			foreach (EventWaitHandle signal in _events.Values)
			{
				signal.Dispose();
			}
			_events.Clear();
			_stopListening.Dispose();
		}
	}
}
