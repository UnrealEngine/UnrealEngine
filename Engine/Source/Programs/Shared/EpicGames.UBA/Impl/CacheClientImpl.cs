// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace EpicGames.UBA.Impl
{
	internal class RootPathsImpl : IRootPaths
	{
		nint _handle = IntPtr.Zero;
		readonly ILogger _logger;

		#region DllImport
		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint RootPaths_Create(nint logWriter);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void RootPaths_Destroy(nint rootPaths);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern bool RootPaths_RegisterRoot(nint rootPaths, string root, bool includeInKey, byte id);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern bool RootPaths_RegisterSystemRoots(nint rootPaths, byte id);
		#endregion

		#region IDisposable
		~RootPathsImpl() => Dispose(false);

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

			if (_handle != IntPtr.Zero)
			{
				RootPaths_Destroy(_handle);
				_handle = IntPtr.Zero;
			}
		}
		#endregion

		public RootPathsImpl(ILogger logger)
		{
			_logger = logger;
			_handle = RootPaths_Create(_logger.GetHandle());
		}

		public bool RegisterRoot(string path, bool includeInKey, byte id)
		{
			return RootPaths_RegisterRoot(_handle, path, includeInKey, id);
		}

		public bool RegisterSystemRoots(byte startId)
		{
			return RootPaths_RegisterSystemRoots(_handle, startId);
		}

		public nint GetHandle() => _handle;
	}

	internal class CacheClientImpl : ICacheClient
	{
		nint _handle = IntPtr.Zero;
		readonly ISessionServer _sessionServer;

		public delegate void ExitCallback(nint userData, nint handle);

		#region DllImport
		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint ProcessStartInfo_Create(string application, string arguments, string workingDir, string description, uint priorityClass, ulong outputStatsThresholdMs, bool trackInputs, string logFile, ExitCallback? exit);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void ProcessStartInfo_Destroy(nint server);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint CacheClient_Create(nint session, bool reportMissReason, string crypto);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern bool CacheClient_Connect(nint cacheClient, string host, int port);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern bool CacheClient_WriteToCache(nint cacheClient, nint rootPaths, uint bucket, nint info, byte[] inputs, uint inputsSize, byte[] outputs, uint outputsSize);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint CacheClient_FetchFromCache2(nint cacheClient, nint rootPaths, uint bucket, nint info);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern nint CacheResult_GetLogLine(nint result, uint index);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern uint CacheResult_GetLogLineType(nint result, uint index);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void CacheResult_Delete(nint result);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void CacheClient_RequestServerShutdown(nint cacheClient, string reason);

		[DllImport("UbaHost", CharSet = CharSet.Auto)]
		static extern void CacheClient_Destroy(nint cacheClient);
		#endregion

		#region IDisposable
		~CacheClientImpl() => Dispose(false);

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

			if (_handle != IntPtr.Zero)
			{
				CacheClient_Destroy(_handle);
				_handle = IntPtr.Zero;
			}
		}
		#endregion

		public CacheClientImpl(ISessionServer server, bool reportMissReason, string crypto)
		{
			_sessionServer = server;
			_handle = CacheClient_Create(_sessionServer.GetHandle(), reportMissReason, crypto);
		}

		public bool Connect(string host, int port)
		{
			return CacheClient_Connect(_handle, host, port);
		}

		public bool WriteToCache(IRootPaths rootPaths, uint bucket, IProcess process, byte[] inputs, uint inputsSize, byte[] outputs, uint outputsSize)
		{
			return CacheClient_WriteToCache(_handle, rootPaths.GetHandle(), bucket, process.GetHandle(), inputs, inputsSize, outputs, outputsSize);
		}

		public FetchFromCacheResult FetchFromCache(IRootPaths rootPaths, uint bucket, ProcessStartInfo info)
		{
			nint si = ProcessStartInfo_Create(info.Application, info.Arguments, info.WorkingDirectory, info.Description, (uint)info.Priority, info.OutputStatsThresholdMs, info.TrackInputs, info.LogFile ?? String.Empty, null);
			nint result = CacheClient_FetchFromCache2(_handle, rootPaths.GetHandle(), bucket, si);
			ProcessStartInfo_Destroy(si);

			if (result == IntPtr.Zero)
			{
				return new FetchFromCacheResult(false, []);
			}

			string? line = Marshal.PtrToStringAuto(CacheResult_GetLogLine(result, 0));
			if (line == null)
			{
				return new FetchFromCacheResult(true, []);
			}

			List<string> logLines = [];
			while (line != null)
			{
				logLines.Add(line);
				line = Marshal.PtrToStringAuto(CacheResult_GetLogLine(result, (uint)logLines.Count));
			}

			return new FetchFromCacheResult(true, logLines);
		}

		public void RequestServerShutdown(string reason)
		{
			CacheClient_RequestServerShutdown(_handle, reason);
		}

		public nint GetHandle() => _handle;
	}
}
