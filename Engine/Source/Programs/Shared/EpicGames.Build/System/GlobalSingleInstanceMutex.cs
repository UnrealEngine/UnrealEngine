// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;

namespace UnrealBuildBase
{
	/// <summary>
	/// System-wide mutex allowing only one instance of the program to run at a time
	/// </summary>
	public class GlobalSingleInstanceMutex : IDisposable
	{
		/// <summary>
		/// The global mutex instance
		/// </summary>
		Mutex? _globalMutex;

		/// <summary>
		/// A single-threaded scheduler to run the mutex acquire / release on, to make this class safe for use within an async context.
		/// </summary>
		SingleThreadTaskScheduler _scheduler = new();

		/// <summary>
		/// Constructor. Attempts to acquire the global mutex
		/// </summary>
		/// <param name="mutexName">Name of the mutex to acquire</param>
		/// <param name="bWaitMutex">Allow waiting for the mutex to be acquired</param>
		public GlobalSingleInstanceMutex(string mutexName, bool bWaitMutex)
		{
			try
			{
				RunActionOnScheduler(() => GetMutex(mutexName, bWaitMutex));
			}
			catch
			{
				// If we can't construct the object fully then we should dispose our resources otherwise they would leak.
				_globalMutex?.Dispose();
				_scheduler.Dispose();
				throw;
			}
		}

		/// <summary>
		/// Gets the name of a mutex unique for the given path
		/// </summary>
		/// <param name="name">Base name of the mutex</param>
		/// <param name="uniquePath">Path to identify a unique mutex</param>
		public static string GetUniqueMutexForPath(string name, string uniquePath)
		{
			// generate an IoHash of the path, as GetHashCode is not guaranteed to generate a stable hash
			return $"Global\\{name}_{IoHash.Compute(uniquePath.ToUpperInvariant())}";
		}

		/// <summary>
		/// Gets the name of a mutex unique for the given path
		/// </summary>
		/// <param name="name">Base name of the mutex</param>
		/// <param name="uniquePath">Path to identify a unique mutex</param>
		public static string GetUniqueMutexForPath(string name, FileSystemReference? uniquePath) => GetUniqueMutexForPath(name, uniquePath?.FullName ?? String.Empty);

		/// <summary>
		/// Release the mutex and dispose of the object
		/// </summary>
		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		/// <summary>
		/// Overridable dispose method
		/// </summary>
		/// <param name="disposing">Whether the object should be disposed</param>
		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
				RunActionOnScheduler(() => _globalMutex?.ReleaseMutex());
				_globalMutex?.Dispose();
				_globalMutex = null;
				_scheduler.Dispose();
			}
		}

		private void RunActionOnScheduler(Action action)
		{
			Task getMutexTask = Task.Factory.StartNew(action, CancellationToken.None, TaskCreationOptions.None, _scheduler);
			getMutexTask.GetAwaiter().GetResult();
		}

		private void GetMutex(string mutexName, bool bWaitMutex)
		{
			// Try to create the mutex, with it initially locked
			_globalMutex = new Mutex(true, mutexName, out bool bCreatedMutex);

			// If we didn't create the mutex, we can wait for it or fail immediately
			if (!bCreatedMutex)
			{
				if (bWaitMutex)
				{
					try
					{
						_globalMutex.WaitOne();
					}
					catch (AbandonedMutexException)
					{
					}
				}
				else
				{
					throw new BuildLogEventException(new CompilationResultException(CompilationResult.ConflictingInstance), "A conflicting instance of {Mutex} is already running.", mutexName);
				}
			}
		}
	}
}
