// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;

namespace EpicGames.UBA.Impl
{
	internal class ProcessFinishedInfoImpl : IProcessFinishedInfo
	{
		#region DllImport
		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern uint ProcessHandle_GetExitCode(nint process);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern byte ProcessHandle_GetExecutionType(nint process);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint ProcessHandle_GetExecutingHost(nint process);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint ProcessHandle_GetLogLine(nint process, uint index);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern byte ProcessHandle_GetLogLineType(nint process, uint index);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern ulong ProcessHandle_GetTotalProcessorTime(nint process);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern ulong ProcessHandle_GetTotalWallTime(nint process);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern ulong ProcessHandle_GetPeakMemory(nint process);
		#endregion

		internal ProcessFinishedInfoImpl(object userData, nint processHandle)
		{
			_userData = userData;
			_processHandle = processHandle;
		}
		readonly object _userData;
		readonly nint _processHandle;

		public ProcessExecutionType ExecutionType => (ProcessExecutionType)ProcessHandle_GetExecutionType(_processHandle);
		public int ExitCode => (int)ProcessHandle_GetExitCode(_processHandle);
		public List<string> LogLines
		{
			get
			{
				List<string> logLines = [];
				string? line = Marshal.PtrToStringAuto(ProcessHandle_GetLogLine(_processHandle, 0));
				while (line != null)
				{
					logLines.Add(line);
					line = Marshal.PtrToStringAuto(ProcessHandle_GetLogLine(_processHandle, (uint)logLines.Count));
				}
				return logLines;
			}
		}
		public List<ProcessLogLine> LogEntries
		{
			get
			{
				List<ProcessLogLine> logEntries = [];
				string? line = Marshal.PtrToStringAuto(ProcessHandle_GetLogLine(_processHandle, 0));
				while (line != null)
				{
					uint index = (uint)logEntries.Count;
					logEntries.Add(new(line, (LogEntryType)ProcessHandle_GetLogLineType(_processHandle, index)));
					line = Marshal.PtrToStringAuto(ProcessHandle_GetLogLine(_processHandle, index + 1));
				}
				return logEntries;
			}
		}
		public string? ExecutingHost => Marshal.PtrToStringAuto(ProcessHandle_GetExecutingHost(_processHandle));
		public TimeSpan TotalProcessorTime => new((long)ProcessHandle_GetTotalProcessorTime(_processHandle));
		public TimeSpan TotalWallTime => new((long)ProcessHandle_GetTotalWallTime(_processHandle));
		public ulong PeakMemoryUsed => ProcessHandle_GetPeakMemory(_processHandle);
		public object UserData => _userData;
		public nint ProcessHandle => _processHandle;
	}

	internal class SchedulerProcess
	{
		#region DllImport
		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void ProcessStartInfo_SetExitedCallback(nint info, ExitCallback? exitedFunc, nint exitedUserData);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void ProcessStartInfo_Destroy(nint info);
		#endregion

		public SchedulerProcess(SchedulerImpl scheduler, ProcessStartInfo info, object userData)
		{
			_scheduler = scheduler;
			_userData = userData;
			_exitCallbackDelegate = RaiseExited;

			// Hand native a GCHandle to this object as the process userData, so the scheduler-wide predicted-memory
			// callback (which is invoked with that userData) can recover the owning SchedulerProcess. The handle is
			// only needed when a predicted-memory callback is registered; otherwise pass zero.
			if (scheduler._processPredictedMemoryCallback != null)
			{
				_selfHandle = GCHandle.Alloc(this);
			}
			nint nativeThis = _selfHandle.IsAllocated ? GCHandle.ToIntPtr(_selfHandle) : IntPtr.Zero;

			// Build the native start info, then attach the exit callback and our native this handle as user data (*not* the
			// client-provided user data) in one call.
			StartInfoHandle = scheduler.CreateProcessStartInfo(info);
			ProcessStartInfo_SetExitedCallback(StartInfoHandle, _exitCallbackDelegate, nativeThis);
		}

		public object UserData => _userData;

		/// <summary>
		/// Frees the native start info. Scheduler_EnqueueProcess keeps its own copy.
		/// </summary>
		public void DestroyStartInfo()
		{
			ProcessStartInfo_Destroy(StartInfoHandle);
			StartInfoHandle = IntPtr.Zero;
		}

		void RaiseExited(nint userData, nint processHandle, ref byte exitedResponse)
		{
			// This to prevent a (most likely impossible) race condition (Index is set after process is enqueued)
			while (Index == UInt32.MaxValue)
			{
				Thread.Sleep(1);
			}

			//ProcessImpl process = new(handle);
			ProcessFinishedInfoImpl info = new(_userData, processHandle);

			exitedResponse = (byte)_scheduler._processFinishedCallback!.Invoke(info);
		}

		public void FreeHandle()
		{
			if (_selfHandle.IsAllocated)
			{
				_selfHandle.Free();
			}
		}

		public delegate void ExitCallback(nint userData, nint processHandle, ref byte exitedResponse);
		readonly SchedulerImpl _scheduler;
		readonly object _userData;
		readonly ExitCallback _exitCallbackDelegate;
		GCHandle _selfHandle;
		public nint StartInfoHandle;
		public uint Index = UInt32.MaxValue;
	}

	internal class SchedulerImpl : IScheduler
	{
		#region DllImport
		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint Scheduler_Create3(nint session, nint[] cacheClients, uint cacheClientCount, nint config);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void Scheduler_Destroy(nint scheduler);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void Scheduler_Start(nint scheduler);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void Scheduler_Cancel(nint scheduler);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern byte Scheduler_IsEmpty(nint scheduler);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern uint Scheduler_EnqueueProcess6(nint scheduler, nint info, float weight, byte canDetour, byte canExecuteRemotely, byte crossCapabilities, int[]? dependencies, int dependencyCount, byte[]? knownInputs, int knownInputsBytes, uint knownInputsCount, uint cacheBucket, ulong memoryGroup, ulong predictedMemoryUsage);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern float Scheduler_GetProcessWeightThatCanRunRemotelyNow3(nint scheduler, out float totalWeight, out float crossArchitecture, out float crossPlatform, out float crossArchAndPlatform);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void Scheduler_GetProcessWeightRemainingRemotely(nint scheduler, out float totalWeight, out float crossArchitecture, out float crossPlatform, out float crossArchAndPlatform);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern float Scheduler_SetAllowDisableRemoteExecution(nint scheduler, byte allow);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void Scheduler_SetPredictedMemoryCallback(nint scheduler, PredictedMemoryCallback predictedMemory);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint Config_AddTable(nint config, string name);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void ConfigTable_AddValueString(nint table, string name, string value);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint ProcessStartInfo_Create3(nint config, string configTable);
		#endregion

		delegate ulong PredictedMemoryCallback(nint userData);
		private PredictedMemoryCallback? _predictedMemoryCallbackDelegate;

		// Config table keys for a process start info. These must match the keys read by ProcessStartInfoHolder::Apply
		// on the native side (UbaProcessStartInfoHolder.cpp).
		const string ConfigKeyApplication = "Application";
		const string ConfigKeyArguments = "Arguments";
		const string ConfigKeyWorkingDir = "WorkingDir";
		const string ConfigKeyDescription = "Description";
		const string ConfigKeyLogFile = "LogFile";
		const string ConfigKeyPriorityClass = "PriorityClass";
		const string ConfigKeyTrackInputs = "TrackInputs";
		const string ConfigKeyRootsHandle = "RootsHandle";
		const string ConfigKeyShouldWriteToDisk = "ShouldWriteToDisk";
		const string ConfigKeyStoreFilesCompressed = "StoreFilesCompressed";

		nint _schedulerHandle = IntPtr.Zero;
		readonly IConfig _config;
		/// <summary>
		/// Guards the process config table (native config is not thread-safe) and _processes.
		/// </summary>
		readonly Lock _enqueueLock = new();
		internal Func<IProcessFinishedInfo, ProcessFinishedResponse>? _processFinishedCallback;
		internal Func<object, ulong>? _processPredictedMemoryCallback;
		readonly List<SchedulerProcess> _processes = [];

		/// <summary>
		/// Config table reused for every enqueued process, since the native config cannot remove tables.
		/// </summary>
		readonly string _processConfigTableName = Guid.NewGuid().ToString("N");

		/// <summary>
		/// Native handle of the process config table.
		/// </summary>
		readonly nint _processConfigTable;

		/// <summary>
		/// Native handle of the config that the process config table is added to.
		/// </summary>
		nint ConfigHandle => _config.GetHandle();

		internal SchedulerImpl(ISessionServer server, IEnumerable<ICacheClient> cacheClients, IConfig config, int maxLocalProcessors, bool forceRemote)
		{
			_config = config;

			nint[] cc = new nint[cacheClients.Count()];
			uint cacheClientCount = 0;
			foreach (ICacheClient client in cacheClients)
			{
				cc[cacheClientCount++] = client.GetHandle();
			}

			config.AddValue("Scheduler", "MaxLocalProcessors", maxLocalProcessors.ToString());
			if (forceRemote)
			{
				config.AddValue("Scheduler", "ForceRemote", "True");
			}
			_processConfigTable = Config_AddTable(config.GetHandle(), _processConfigTableName);
			_schedulerHandle = Scheduler_Create3(server.GetHandle(), cc, cacheClientCount, config.GetHandle());
		}

		/// <summary>
		/// Creates the native start info for a process through the process config table. Unwritten keys fall back to the root config table.
		/// </summary>
		/// <param name="info">Start info of the process</param>
		/// <returns>Native start info handle, to be freed with ProcessStartInfo_Destroy</returns>
		internal nint CreateProcessStartInfo(ProcessStartInfo info)
		{
			lock (_enqueueLock)
			{
				// Every key is written each time so no value from the previous process carries over
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyApplication, info.Application);
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyArguments, info.Arguments);
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyWorkingDir, info.WorkingDirectory);
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyDescription, info.Description);
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyLogFile, info.LogFile ?? String.Empty);
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyPriorityClass, ((uint)info.Priority).ToString());
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyTrackInputs, info.TrackInputs ? "true" : "false");
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyRootsHandle, info.RootsHandle.ToString());
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyShouldWriteToDisk, info.SkipWriteToDisk ? "false" : "true");
				ConfigTable_AddValueString(_processConfigTable, ConfigKeyStoreFilesCompressed, info.StoreFilesCompressed ? "true" : "false");
				return ProcessStartInfo_Create3(ConfigHandle, _processConfigTableName);
			}
		}

		public void Start()
		{
			Scheduler_Start(_schedulerHandle);
		}

		public uint EnqueueProcess(ProcessStartInfo info, double weight, bool canDetour, bool canExecuteRemotely, byte crossCapabilities, int[]? dependencies, byte[]? knownInputs, uint knownInputsCount, uint cacheBucket, ulong memoryGroup, ulong predictedMemoryUsage, object userData)
		{
			SchedulerProcess process = new(this, info, userData);
			uint index;
			try
			{
				index = Scheduler_EnqueueProcess6(_schedulerHandle, process.StartInfoHandle, (float)weight, (byte)(canDetour ? 1 : 0), (byte)(canExecuteRemotely ? 1 : 0), crossCapabilities, dependencies, dependencies != null ? dependencies.Length : 0, knownInputs, knownInputs != null ? knownInputs.Length : 0, knownInputsCount, cacheBucket, memoryGroup, predictedMemoryUsage);
			}
			finally
			{
				process.DestroyStartInfo();
			}
			process.Index = index;
			lock (_enqueueLock)
			{
				_processes.Add(process);
			}
			return index;
		}

		public void Cancel()
		{
			Scheduler_Cancel(_schedulerHandle);
		}

		public void SetProcessFinishedCallback(Func<IProcessFinishedInfo, ProcessFinishedResponse> processFinished)
		{
			_processFinishedCallback = processFinished;
		}

		public void SetProcessPredictedMemoryCallback(Func<object, ulong> predictedMemory)
		{
			_processPredictedMemoryCallback = predictedMemory;

			// Register a single native callback for all processes. It is invoked with the per-process userData, which is
			// a GCHandle to the owning SchedulerProcess (set in its constructor when a callback is present). Keep the
			// delegate referenced so it isn't collected while native holds it.
			_predictedMemoryCallbackDelegate = RaisePredictedMemory;
			Scheduler_SetPredictedMemoryCallback(_schedulerHandle, _predictedMemoryCallbackDelegate);
		}

		private ulong RaisePredictedMemory(nint schedulerProcessPtr)
		{
			if (schedulerProcessPtr == IntPtr.Zero)
			{
				return 0;
			}
			SchedulerProcess? process = GCHandle.FromIntPtr(schedulerProcessPtr).Target as SchedulerProcess;
			if (process is null)
			{
				return 0;
			}

			return _processPredictedMemoryCallback!.Invoke(process.UserData);
		}

		public void SetAllowDisableRemoteExecution()
		{
			Scheduler_SetAllowDisableRemoteExecution(_schedulerHandle, 1);
		}

		public bool IsEmpty => Scheduler_IsEmpty(_schedulerHandle) != 0;

		public void GetProcessWeightThatCanRunRemotelyNow(out double totalWeight, out double crossArchitecture, out double crossPlatform, out double crossArchAndPlatform)
		{
			float totalWeight_;
			float crossArchitecture_;
			float crossPlatform_;
			float crossArchAndPlatform_;
			Scheduler_GetProcessWeightThatCanRunRemotelyNow3(_schedulerHandle, out totalWeight_, out crossArchitecture_, out crossPlatform_, out crossArchAndPlatform_);
			totalWeight = totalWeight_;
			crossArchitecture = crossArchitecture_;
			crossPlatform = crossPlatform_;
			crossArchAndPlatform = crossArchAndPlatform_;
		}

		public void GetProcessWeightRemainingRemotely(out double totalWeight, out double crossArchitecture, out double crossPlatform, out double crossArchAndPlatform)
		{
			Scheduler_GetProcessWeightRemainingRemotely(_schedulerHandle, out float totalWeight_, out float crossArchitecture_, out float crossPlatform_, out float crossArchAndPlatform_);
			totalWeight = totalWeight_;
			crossArchitecture = crossArchitecture_;
			crossPlatform = crossPlatform_;
			crossArchAndPlatform = crossArchAndPlatform_;
		}

		public nint GetHandle() => _schedulerHandle;

		#region IDisposable
		~SchedulerImpl() => Dispose(false);

		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
			}

			if (_schedulerHandle != IntPtr.Zero)
			{
				Scheduler_Destroy(_schedulerHandle);
				_schedulerHandle = IntPtr.Zero;
			}

			// Free the GCHandles handed to native as per-process userData. Done after Scheduler_Destroy so native can no
			// longer invoke the predicted-memory callback.
			foreach (SchedulerProcess process in _processes)
			{
				process.FreeHandle();
			}
		}
		#endregion
	}
}
