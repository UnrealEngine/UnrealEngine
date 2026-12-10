// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal sealed record ToolInstallationSizeScope(ToolId ToolId, ToolDeploymentId DeploymentId, string ManagedRoot, string Directory);
	internal sealed record ToolInstallationSize(long? Bytes, string Help);

	/// <summary>Bounds filesystem work across panel and window lifetimes, including reads that outlive cancellation.</summary>
	sealed class ToolInstallationSizeReader : IDisposable
	{
		sealed class Request : IDisposable
		{
			readonly object _lockObject = new object();
			bool _disposed;
			public ToolInstallationSizeScope Scope { get; }
			public CancellationTokenSource Cancellation { get; } = new CancellationTokenSource();
			public TaskCompletionSource<ToolInstallationSize> Completion { get; } = new TaskCompletionSource<ToolInstallationSize>(TaskCreationOptions.RunContinuationsAsynchronously);

			public Request(ToolInstallationSizeScope scope) => Scope = scope;

			public void Stop()
			{
				lock (_lockObject)
				{
					if (!_disposed)
					{
						Cancellation.Cancel();
					}
				}
			}

			public void Dispose()
			{
				lock (_lockObject)
				{
					_disposed = true;
					Cancellation.Dispose();
				}
			}
		}

		readonly object _lockObject = new object();
		readonly ILogger<ToolInstallationSizeReader> _logger;
		readonly Func<ToolInstallationSizeScope, CancellationToken, ToolInstallationSize> _read;
		readonly TimeSpan _timeout;
		[SuppressMessage("Usage", "CA2213:Disposable fields should be disposed", Justification = "The worker owns disposal after its synchronous traversal returns. Shutdown cancels the request without waiting for a blocked filesystem call.")]
		Request? _active;
		Request? _queued;
		bool _disposed;

		public ToolInstallationSizeReader(ILogger<ToolInstallationSizeReader> logger)
			: this(logger, (scope, token) => ReadSize(scope, 100000, token), TimeSpan.FromSeconds(5))
		{
		}

		internal ToolInstallationSizeReader(ILogger<ToolInstallationSizeReader> logger,
			Func<ToolInstallationSizeScope, CancellationToken, ToolInstallationSize> read, TimeSpan timeout)
		{
			_logger = logger;
			_read = read;
			_timeout = timeout;
		}

		public async Task<ToolInstallationSize> ReadAsync(ToolInstallationSizeScope scope, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			Request request = new Request(scope);
			lock (_lockObject)
			{
				if (_disposed)
				{
					request.Dispose();
					return new ToolInstallationSize(null, "The size reader is stopped.");
				}
				if (_active == null)
				{
					_active = request;
					_ = Task.Run(() => Run(request), CancellationToken.None);
				}
				else
				{
					_queued?.Completion.TrySetResult(new ToolInstallationSize(null, "A newer size request replaced this request."));
					_queued?.Dispose();
					_queued = request;
				}
			}
			try
			{
				return await request.Completion.Task.WaitAsync(_timeout, cancellationToken).ConfigureAwait(false);
			}
			catch (TimeoutException)
			{
				StopRequest(request);
				return new ToolInstallationSize(null, "The size estimate exceeded its five-second wait budget. Other tool actions remain available.");
			}
			catch (OperationCanceledException)
			{
				StopRequest(request);
				throw;
			}
		}

		void StopRequest(Request request)
		{
			lock (_lockObject)
			{
				request.Stop();
				if (ReferenceEquals(_queued, request))
				{
					_queued = null;
					request.Dispose();
				}
			}
		}

		void Run(Request request)
		{
			while (true)
			{
				try
				{
					request.Completion.TrySetResult(_read(request.Scope, request.Cancellation.Token));
				}
				catch (OperationCanceledException) when (request.Cancellation.IsCancellationRequested)
				{
					request.Completion.TrySetResult(new ToolInstallationSize(null, "The size estimate was cancelled."));
				}
				catch (Exception exception)
				{
					_logger.LogWarning(exception, "Unable to estimate installation size for {ToolId}", request.Scope.ToolId);
					request.Completion.TrySetResult(new ToolInstallationSize(null, "The complete installation folder could not be read."));
				}
				finally
				{
					request.Dispose();
				}
				lock (_lockObject)
				{
					// The slot stays occupied until the synchronous read actually returns.
					_active = _queued;
					_queued = null;
					if (_active == null)
					{
						return;
					}
					request = _active;
				}
			}
		}

		internal static ToolInstallationSize ReadSize(ToolInstallationSizeScope scope, int maxEntries, CancellationToken cancellationToken)
		{
			if (!ManagedToolStorage.IsSamePath(scope.Directory, ManagedToolStorage.GetDeploymentDirectory(scope.ManagedRoot, scope.ToolId, scope.DeploymentId).FullName)
				|| !ManagedToolStorage.TryValidateOwnedToolDirectory(scope.ManagedRoot, scope.ToolId, out string? _)
				|| !ManagedToolStorage.TryValidateDeploymentDirectory(scope.ManagedRoot, scope.ToolId, scope.DeploymentId, out string? _))
			{
				return new ToolInstallationSize(null, "A validated tool-specific installation folder is required for this estimate.");
			}
			Stack<DirectoryInfo> directories = new Stack<DirectoryInfo>();
			directories.Push(new DirectoryInfo(scope.Directory));
			long bytes = 0;
			int entries = 0;
			while (directories.TryPop(out DirectoryInfo? directory))
			{
				cancellationToken.ThrowIfCancellationRequested();
				if ((directory.Attributes & FileAttributes.ReparsePoint) != 0)
				{
					continue;
				}
				foreach (FileSystemInfo entry in directory.EnumerateFileSystemInfos())
				{
					cancellationToken.ThrowIfCancellationRequested();
					if (++entries > maxEntries)
					{
						return new ToolInstallationSize(null, "The size estimate exceeded its directory entry budget.");
					}
					if ((entry.Attributes & FileAttributes.ReparsePoint) != 0)
					{
						continue;
					}
					if (entry is DirectoryInfo child)
					{
						directories.Push(child);
					}
					else if (entry is FileInfo file)
					{
						bytes = checked(bytes + file.Length);
					}
				}
			}
			return new ToolInstallationSize(bytes, "Estimated logical file bytes in this deployment folder. Links are excluded. This is not allocated disk space or the total application footprint.");
		}

		public void Dispose()
		{
			lock (_lockObject)
			{
				_disposed = true;
				_active?.Stop();
				_queued?.Completion.TrySetResult(new ToolInstallationSize(null, "The size reader is stopped."));
				_queued?.Dispose();
				_queued = null;
			}
		}
	}
}
