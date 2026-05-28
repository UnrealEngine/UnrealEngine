// Copyright Epic Games, Inc. All Rights Reserved.
#nullable enable

using System;
using System.Buffers;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using EpicGames.Core;
using Microsoft.Extensions.Logging;


namespace AutomationTool
{
	// TransferProgress moved to Common/TransferProgress.cs (linked via csproj).
	// ServerError + ServerErrorCategory moved to Common/ServerError.cs (linked via csproj).
	// DiagnosisReport + DiagnosisStep + DiagnosisStatus moved to Common/DiagnosisReport.cs.

	/// <summary>
	/// Host-side client for the RemoteFileManager Android device server.
	///
	/// THREAD SAFETY
	/// =============
	/// An AndroidFileClient instance is NOT thread-safe. The underlying socket is a
	/// single-threaded duplex stream — concurrent operations on the same instance
	/// will interleave bytes on the wire and produce undefined behavior (typically
	/// "implausible size" warnings followed by socket desync and connection close).
	///
	/// The intended usage pattern is one client instance per device, used by one
	/// caller (one thread) at a time. RunDualTransfer creates a SECOND client
	/// (over WiFi) to parallelize transfers — each client owns its own socket.
	/// LastError is updated without locking and reflects the most recent failure
	/// from whichever thread set it last; in single-caller usage this is exactly
	/// what the contract promises (read LastError immediately after a false return).
	///
	/// If you need parallel transfers to the same device, instantiate multiple
	/// AndroidFileClient objects — do not share one across threads.
	/// </summary>
	public class AndroidFileClient : IDeviceFileClient
	{
		public delegate bool ShellOutputCallbackType(object? Data, string Message);

		protected static ILogger Logger => Log.Logger;

		private const bool TimeBatching = false;

		private const int DefaultPort = 57099;

		// Protocol version gates.
		//
		// Bilateral-gate contract: any wire-format change MUST be gated on BOTH the host
		// (this file) AND the server (DeviceCode/RemoteFileManager.java) sides at the SAME
		// version threshold. Missing the gate on either side causes socket desync, which
		// typically manifests as a hang on the next read, an "implausible size" warning in
		// ResultSize(), or corrupted data. Negotiation uses min(client_max, server_version);
		// only behaviors that pass BOTH the host's `ActiveVersion >= N` and the server's
		// `ClientVersion >= N` checks are exercised on the wire.
		//
		// See docs/superpowers/specs/2026-04-29-pull-mtime-design.md for the v104 contract
		// and docs/superpowers/plans/ for prior version histories.
		private const int ServerVersion_Min = 100;
		private const int ServerVersion_Max = 105;                       // was 104
		private const int ServerVersion_Handshake = 101;
		private const int ServerVersion_WiFiStable = 102;
		private const int ServerVersion_FileReadCompressed = 102;  // v102+ has command 28 (FileReadCompressed)
		private const int ServerVersion_WriteNull = 102;  // v102+ has command 29 (FileWriteNull)  // v101 WiFi server crashes on CloseConnection; safe from v102
		private const int ServerVersion_QueryStorage = 103;  // v103+ has command 30 (QueryStorage)
		private const int ServerVersion_FileMTime = 104;                 // v104+: inline mtime on read responses, T flag on DirList, SetMTime cmd 31
		private const int ServerVersion_CompressedHandshake = 105;       // v105+: cmd 32 FileWriteCompressedHandshake with inprogress-data resume support (GZIP/Brotli only)
		private const int FILE_BUFFERSIZE = 65536 * 16;
		private const int SOCKET_READBUFFER = 1024 * 1024;
		private const int SOCKET_SENDBUFFER = 1024 * 1024;
		private const int BATCH_BUFFERSIZE = !TimeBatching ? 65536 * 16 : 200000000;
		private const int BATCH_SENDSIZE = 65536 * 16;

		private string Device;
		private int ServerPort;
		private int HostPort;

		private string ActivePackageName = "";
		private string ActiveToken = "";
		private string ActiveIPAddress = "127.0.0.1";
		private volatile int ActiveVersion = 0;
		private string _SupportedCompression = "";
		public string SupportedCompression => _SupportedCompression;

		// Last categorized error from the most recent failed operation on this client.
		// Cleared by ClearLastError() (called at the top of every public op). Callers may
		// inspect LastError after a `false` return to surface specific reasons / suggestions.
		// Thread-safety: writes/reads are intentionally lock-free; ops on a single client are
		// already serialized by the socket. Two parallel callers on the same client are not
		// supported and produce undefined LastError ordering — which is correct (the underlying
		// socket would also be undefined in that case).
		private ServerError? _LastError;
		public ServerError? LastError => _LastError;
		private void ClearLastError()
		{
			_LastError = null;
		}
		private void SetLastError(ServerError Err)
		{
			_LastError = Err;
		}
		public char BestCompression =>
			_SupportedCompression.Contains('O') ? 'O' :
			_SupportedCompression.Contains('B') ? 'B' : 'Z';

		private static OptimalADB adb = new OptimalADB();

		// Custom ADB path saved by the user (overrides default; ANDROID_HOME still wins).
		public static string? CustomAdbPath { get; private set; }

		public static void SetAdbPath(string path)
		{
			CustomAdbPath = path;
			adb = new OptimalADB(path);
		}

		public static string GetAdbExecutable() => adb.Executable;
		static string LastListenDevice = "";
		static bool bHave_ss = true;
		static bool bHave_netstat = true;

		private Socket? ClientSocket = null;

		private FileStream? RecordFile = null;
		private BufferedStream? RecordStream = null;
		private bool bBlockSend = false;

		private byte[]? BatchBuffer = null;
		private int BatchBufferIndex = 0;

		private string LastBaseDir = "";
		private readonly object _baseDirLock = new object();

		public readonly SemaphoreSlim TransferSemaphore = new SemaphoreSlim(1, 1);

		private static int Command_Terminate = 0;
		private static int Command_Close = 1;
		private static int Command_Info = 2;
		private static int Command_Query = 3;
		private static int Command_GetProp = 4;
		private static int Command_SetBaseDir = 5;

		private static int Command_DirExists = 10;
		private static int Command_DirList = 11;
		private static int Command_DirListFlat = 12;
		private static int Command_DirCreate = 13;
		private static int Command_DirDelete = 14;
		private static int Command_DirDeleteRecurse = 15;

		private static int Command_FileExists = 20;
		private static int Command_FileDelete = 21;
		private static int Command_FileCopy = 22;
		private static int Command_FileMove = 23;
		private static int Command_FileRead = 24;
		private static int Command_FileWrite = 25;
		private static int Command_FileWriteCompressed = 26;
		private static int Command_FileWriteHandshake = 27;
		private static int Command_FileReadCompressed = 28;
		private static int Command_FileWriteNull = 29;
		private static int Command_QueryStorage = 30;
		private static int Command_SetMTime = 31;
		private static int Command_FileWriteCompressedHandshake = 32;

		// ------------------ Helpers to deal with ADB ------------------ 

		// optional way to talk directly with the adbd instead of shelling out to adb.exe
		public class OptimalADB
		{
			private const int DefaultPort = 5037;

			public string Executable { get; private set; } = "";
			private int Port = 6037;
			private Socket? ClientSocket = null;

			private readonly object SyncLock = new object();

			private string LastShellDevice = "";
			private string LastShellFeatures = "";

			// header is 1 byte id, 4 byte uint32 length
			private static int kHeaderSize = 1 + 4;

			private const int kIdStdin = 0;
			private const int kIdStdOut = 1;
			private const int kIdStdErr = 2;
			private const int kIdExit = 3;
			private const int kIdCloseStdin = 4;
			private const int kIdWindowSizeChange = 5;
			private const int kIdInvalid = 255;

			public OptimalADB(string ADBExecutable = "", int inPort = DefaultPort)
			{
				Executable = (ADBExecutable != "") ? ADBExecutable : Environment.ExpandEnvironmentVariables("%ANDROID_HOME%/platform-tools/adb" + (OperatingSystem.IsWindows() ? ".exe" : ""));
				Port = inPort;
			}

			~OptimalADB()
			{
				CloseConnection();
			}

			private bool OpenConnection()
			{
				if (ClientSocket != null)
				{
					return true;
				}

				// create TCP/IP socket
				try
				{
					IPAddress ipAddr = IPAddress.Parse("127.0.0.1");
					IPEndPoint localEndPoint = new IPEndPoint(ipAddr, Port);

					// create TCP/IP socket
					ClientSocket = new Socket(ipAddr.AddressFamily, SocketType.Stream, ProtocolType.Tcp);
					ClientSocket.Connect(localEndPoint);
				}
				catch (Exception ex)
				{
					// adb server not running so start it
					Logger.LogWarning("ADB direct connection failed ({ExType}: {Message}); attempting to start ADB server...", ex.GetType().Name, ex.Message);
					ClientSocket?.Dispose();
					ClientSocket = null;
					IProcessResult Result = CommandUtils.Run(Executable, "start-server", null, CommandUtils.ERunOptions.NoLoggingOfRunCommand);
					if (Result.ExitCode != 0)
					{
						Logger.LogError("Unable to execute adb to start adb server");
						return false;
					}

					// try again
					return OpenConnection();
				}

				return true;
			}

			private void CloseConnection()
			{
				if (ClientSocket != null)
				{
					try
					{
						ClientSocket.Shutdown(SocketShutdown.Both);
						ClientSocket.Close();
					}
					catch (SocketException se)
					{
						Logger.LogWarning("SocketException: {Arg0}", se.ToString());
					}
					catch (Exception e)
					{
						Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
					}
					finally
					{
						ClientSocket.Dispose();
					}
					ClientSocket = null;
				}
			}

			private bool sendData(string Data)
			{
				if (!OpenConnection())
				{
					return false;
				}

				try
				{
					byte[] buffer = Encoding.UTF8.GetBytes(Data.Length.ToString("X4") + Data);
					int SentBytes = ClientSocket!.Send(buffer);
					return true;
				}
				catch (SocketException Se)
				{
					Logger.LogWarning("ADB socket send failed ({Code}): {Message} — reconnecting on next call", Se.SocketErrorCode, Se.Message);
					CloseConnection();
					return false;
				}
			}

			private bool receiveData(out string Output, bool bOnce = false)
			{
				Output = "";

				if (ClientSocket == null)
				{
					return false;
				}

				byte[] buffer = new byte[65536];

				try
				{
					int bytesRecv = ClientSocket.Receive(buffer);
					string WorkBuffer = Encoding.UTF8.GetString(buffer, 0, bytesRecv);

					if (WorkBuffer.Length >= 4)
					{
						if (WorkBuffer.Substring(0, 4) == "OKAY")
						{
							WorkBuffer = WorkBuffer.Substring(4);
							if (bOnce)
							{
								while (ClientSocket.Available > 0)
								{
									bytesRecv = ClientSocket.Receive(buffer);
									WorkBuffer += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
								}
								Output += WorkBuffer;
								return true;
							}
							int remaining = 0;
							while (true)
							{
								while (ClientSocket.Available > 0 || WorkBuffer.Length < 4)
								{
									bytesRecv = ClientSocket.Receive(buffer);
									WorkBuffer += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
								}
								if (WorkBuffer.Length >= 4)
								{
									if (WorkBuffer.Substring(0, 4) == "OKAY")
									{
										WorkBuffer = WorkBuffer.Substring(4);
										continue;
									}
									try
									{
										remaining = int.Parse(WorkBuffer.Substring(0, 4), System.Globalization.NumberStyles.HexNumber);
										WorkBuffer = WorkBuffer.Substring(4);
										remaining -= WorkBuffer.Length;
									}
									catch (Exception)
									{
										while (ClientSocket.Available > 0)
										{
											bytesRecv = ClientSocket.Receive(buffer);
											WorkBuffer += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
										}
										Output = WorkBuffer;
										return true;
									}
									break;
								}
							}
							while (remaining > 0)
							{
								bytesRecv = ClientSocket.Receive(buffer);
								WorkBuffer += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
								remaining -= bytesRecv;
							}
							Output = WorkBuffer;
							return true;
						}
						else if (WorkBuffer.Substring(0, 4) == "FAIL")
						{
							WorkBuffer = WorkBuffer.Substring(4);
							int remaining = 0;
							while (true)
							{
								while (ClientSocket.Available > 0 || WorkBuffer.Length < 4)
								{
									bytesRecv = ClientSocket.Receive(buffer);
									WorkBuffer += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
								}
								if (WorkBuffer.Length >= 4)
								{
									try
									{
										remaining = int.Parse(WorkBuffer.Substring(0, 4), System.Globalization.NumberStyles.HexNumber);
										WorkBuffer = WorkBuffer.Substring(4);
										remaining -= WorkBuffer.Length;
									}
									catch (Exception)
									{
										while (ClientSocket.Available > 0)
										{
											bytesRecv = ClientSocket.Receive(buffer);
											WorkBuffer += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
										}
										Output = WorkBuffer;
										return false;
									}
									break;
								}
							}
							while (remaining > 0)
							{
								bytesRecv = ClientSocket.Receive(buffer);
								WorkBuffer += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
								remaining -= bytesRecv;
							}
							Output = WorkBuffer;
							return false;
						}
					}

					// fail
					Output = WorkBuffer;
					return false;
				}
				catch (SocketException Se)
				{
					Logger.LogWarning("ADB receive failed ({Code}): {Message}", Se.SocketErrorCode, Se.Message);
					CloseConnection();
					return false;
				}
			}

			private bool execute(string Command, out string Output, bool bOnce = false)
			{
				bool Result = true;
				Output = "";

				if (sendData(Command))
				{
					Result = receiveData(out Output, bOnce);
				}
				return Result;
			}

			private bool executeDevice(string Device, string Command, out string Output, bool bOnce = false)
			{
				if (!execute("host:transport" + (Device == "" ? "-any" : ":" + Device), out Output, true))
				{
					return false;
				}
				return execute(Command, out Output, bOnce);
			}

			public string GetVersion()
			{
				lock (SyncLock)
				{
					string Result;
					execute("host:version", out Result);
					CloseConnection();
					return Result;
				}
			}

			public string GetDevices()
			{
				lock (SyncLock)
				{
					string Result;
					execute("host:devices", out Result);
					CloseConnection();
					return Result;
				
				}
			}

			public string GetFeatures(string Device)
			{
				lock (SyncLock)
				{
					string Result;

					executeDevice(Device, "host:features", out Result);
					CloseConnection();
					return Result;
				
				}
			}

			private string shellEscape(string source)
			{
				// wraps whole thing in ' ' after escaping it with \'
				return "'" + source.Replace("'", "'\\''") + "'";
			}

			public string Shell(string Device, string Command, int Timeout = 0, ShellOutputCallbackType? OutputCallback = null, object? OutputCallbackData = null)
			{
				lock (SyncLock)
				{
					string Result = "FAIL";

					if (Device != LastShellDevice)
					{
						LastShellFeatures = GetFeatures(Device);
						LastShellDevice = Device;
					}

					if (!execute("host:transport" + (Device == "" ? "-any" : ":" + Device), out Result, true))
					{
						CloseConnection();
						return Result;
					}

					bool bUseShellv2 = LastShellFeatures.Contains("shell_v2");
					string ShellCommand = string.Format("shell{0}:{1}", bUseShellv2 ? ",v2" : "", Command);

					Result = "FAIL";
					try
					{
						if (!sendData(ShellCommand))
						{
							CloseConnection();
							return Result;
						}

						byte[] buffer = new byte[65536];
						Result = "";

						while (Result.Length < 4)
						{
							int bytesRecv = ClientSocket!.Receive(buffer, 4, SocketFlags.None);
							Result += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
						}
						if (Result.Substring(0, 4) != "OKAY")
						{
							CloseConnection();
							return Result;
						}
						Result = "";
						string EncodedData = "";

						if (bUseShellv2)
						{
							bool bExit = false;
							while (!bExit)
							{
								if (Timeout > 0 && !ClientSocket!.Poll(Timeout * 1000, SelectMode.SelectRead))
								{
									if (OutputCallback != null)
									{
										Result = "TIMEOUT";
									}
									break;
								}
								int bytesRecv = ClientSocket!.Receive(buffer, kHeaderSize, SocketFlags.None);
								if (bytesRecv <= 0)
								{
									break;
								}

								int id = buffer[0];
								int length = buffer[1] + (buffer[2] << 8) + (buffer[3] << 16) + (buffer[4] << 24);

								while (length > 0)
								{
									int request = length < buffer.Length ? length : buffer.Length;
									bytesRecv = ClientSocket.Receive(buffer, request, SocketFlags.None);
									length -= bytesRecv;

									switch (id)
									{
										case kIdStdOut:
											EncodedData = Encoding.UTF8.GetString(buffer, 0, bytesRecv);
											Result += EncodedData;
											if (OutputCallback != null && !OutputCallback(OutputCallbackData, EncodedData))
											{
												bExit = true;
												break;
											}
											break;
										case kIdStdErr:
											EncodedData = Encoding.UTF8.GetString(buffer, 0, bytesRecv);
											Result += EncodedData;
											if (OutputCallback != null && !OutputCallback(OutputCallbackData, EncodedData))
											{
												bExit = true;
												break;
											}
											break;
										case kIdExit:
											// exit code is buffer[0]
											bExit = true;
											break;
									}
								}
							}
							CloseConnection();
							return Result;
						}

						while (true)
						{
							if (Timeout > 0 && !ClientSocket!.Poll(Timeout * 1000, SelectMode.SelectRead))
							{
								if (OutputCallback != null)
								{
									Result = "TIMEOUT";
								}
								break;
							}
							int bytesRecv = ClientSocket!.Receive(buffer);
							if (bytesRecv <= 0)
							{
								break;
							}
							EncodedData = Encoding.UTF8.GetString(buffer, 0, bytesRecv);
							Result += EncodedData;
							if (OutputCallback != null && !OutputCallback(OutputCallbackData, EncodedData))
							{
								break;
							}
						}
					}
					catch (SocketException Se)
					{
						Logger.LogWarning("ADB shell socket error ({Code}): {Message}", Se.SocketErrorCode, Se.Message);
					}

					CloseConnection();
					return Result;
				
				}
			}

			public string ListForward(string Device)
			{
				lock (SyncLock)
				{
					string Result;

					executeDevice(Device, "host:list-forward", out Result);
					CloseConnection();
					return Result;
				
				}
			}

			public string AddForward(string Device, string Local, string Remote)
			{
				lock (SyncLock)
				{
					string Result;

					executeDevice(Device, "host:forward:" + Local + ";" + Remote, out Result);
					CloseConnection();
					return Result;
				
				}
			}

			public string RemoveForward(string Device, string Local)
			{
				lock (SyncLock)
				{
					string Result;

					executeDevice(Device, "host:killforward:" + Local, out Result, true);
					CloseConnection();
					return Result;
				
				}
			}
		}

		private static string GetAdbCommandLine(string SerialNumber, string Args)
		{
			if (string.IsNullOrEmpty(SerialNumber) == false)
			{
				SerialNumber = "-s " + SerialNumber;
			}

			return string.Format("{0} {1}", SerialNumber, Args);
		}

		static string LastSpewFilename = "";

		public static string? ADBSpewFilter(string Message)
		{
			if (Message.StartsWith("[") && Message.Contains("%]"))
			{
				int LastIndex = Message.IndexOf(":");
				LastIndex = LastIndex == -1 ? Message.Length : LastIndex;

				if (Message.Length > 7)
				{
					string Filename = Message.Substring(7, LastIndex - 7);
					if (Filename == LastSpewFilename)
					{
						return null;
					}
					LastSpewFilename = Filename;
				}
				return Message;
			}
			return Message;
		}

		public static IProcessResult RunAdbCommand(string SerialNumber, string Args, string? Input = null, CommandUtils.ERunOptions Options = CommandUtils.ERunOptions.NoLoggingOfRunCommand, bool bShouldLogCommand = false)
		{
			string AdbCommand = adb.Executable;
			if (Options.HasFlag(CommandUtils.ERunOptions.AllowSpew) || Options.HasFlag(CommandUtils.ERunOptions.SpewIsVerbose))
			{
				LastSpewFilename = "";
				return CommandUtils.Run(AdbCommand, GetAdbCommandLine(SerialNumber, Args), Input, Options, SpewFilterCallback: new ProcessResult.SpewFilterCallbackType(ADBSpewFilter));
			}
			return CommandUtils.Run(AdbCommand, GetAdbCommandLine(SerialNumber, Args), Input, Options);
		}

		public static void GetConnectedDevices(out List<string> Devices)
		{
			Devices = new List<string>();


			string Result = adb.GetDevices();
			if (Result.Length > 0)
			{
				string[] LogLines = Result.Split(new char[] { '\n', '\r' });
				for (int i = 0; i < LogLines.Length; ++i)
				{
					string[] DeviceLine = LogLines[i].Split(new char[] { '\t' });

					if (DeviceLine.Length == 2)
					{
						// the second param should be "device"
						// if it's not setup correctly it might be "unattached" or "powered off" or something like that
						// warning in that case
						if (DeviceLine[1] == "device")
						{
							Devices.Add("@" + DeviceLine[0]);
						}
						else
						{
							Logger.LogWarning("Device attached but in bad state {Arg0}:{Arg1}", DeviceLine[0], DeviceLine[1]);
						}
					}
				}
			}
		}

		// Checks for existing forward of device port and returns local host port if found, otherwise sets one
		public static int ForwardPort_FindOrAdd(string Device, int DevicePort)
		{
			int HostPort = -1;

			// Check if port already forwarded to this device
			string Result = adb.ListForward(Device);
			if (Result.Length > 0)
			{
				string[] LogLines = Result.Split(new char[] { '\n', '\r' });
				for (int i = 0; i < LogLines.Length; ++i)
				{
					string[] DeviceLine = LogLines[i].Split(new char[] { '\t', ' ' });
					if (DeviceLine.Length == 3)
					{
						if (DeviceLine[1].StartsWith("tcp:") && DeviceLine[2].StartsWith("tcp:"))
						{
							int ListDevicePort = -1;
							if (int.TryParse(DeviceLine[2].Substring(4), out ListDevicePort))
							{
								if (ListDevicePort == DevicePort)
								{
									if (int.TryParse(DeviceLine[1].Substring(4), out HostPort))
									{
										return HostPort;
									}
								}
							}
						}
					}
				}
			}

			// request forwarding from an available host port
			Result = adb.AddForward(Device, "tcp:0", "tcp:" + DevicePort.ToString());
			if (Result.Length > 0)
			{
				string[] LogLines = Result.Split(new char[] { '\n', '\r' });
				for (int i = 0; i < LogLines.Length; ++i)
				{
					if (int.TryParse(LogLines[i], out HostPort))
					{
						return HostPort;
					}
				}
			}

			// did not work, return -1 as error
			return -1;
		}

		// Checks for existing forwards of device port and removes them then requests a new one to return
		// This deals better with stale binds and leftover forward requests
		public static int ForwardPort_Add(string Device, int DevicePort)
		{
			int HostPort = -1;

			// Check if port already forwarded to this device
			string Result = adb.ListForward(Device);
			if (Result.Length > 0)
			{
				string[] LogLines = Result.Split(new char[] { '\n', '\r' });
				for (int i = 0; i < LogLines.Length; ++i)
				{
					string[] DeviceLine = LogLines[i].Split(new char[] { '\t', ' ' });
					if (DeviceLine.Length == 3)
					{
						if (DeviceLine[1].StartsWith("tcp:") && DeviceLine[2].StartsWith("tcp:"))
						{
							int ListDevicePort = -1;
							if (int.TryParse(DeviceLine[2].Substring(4), out ListDevicePort))
							{
								if (ListDevicePort == DevicePort)
								{
									adb.RemoveForward(Device, DeviceLine[1]);
								}
							}
						}
					}
				}
			}

			// request forwarding from an available host port
			Result = adb.AddForward(Device, "tcp:0", "tcp:" + DevicePort.ToString());
			if (Result.Length > 0)
			{
				string[] LogLines = Result.Split(new char[] { '\n', '\r' });
				for (int i = 0; i < LogLines.Length; ++i)
				{
					if (int.TryParse(LogLines[i], out HostPort))
					{
						return HostPort;
					}
				}
			}

			// did not work, return -1 as error
			if (Result.Length > 0)
			{
				Logger.LogWarning("ADB port-forward failed. ADB output: {Result}", Result.Trim());
			}
			else
			{
				Logger.LogWarning("ADB port-forward failed: AddForward returned empty output (ADB process may have failed to run)");
			}
			Logger.LogWarning("Check: run `adb devices` to confirm device is connected, or restart ADB with `adb kill-server && adb start-server`");
			return -1;
		}

		public static void ForwardPort_Remove(string Device, int HostPort)
		{
			// request removal of forwarding from host port
			adb.RemoveForward(Device, "tcp:" + HostPort.ToString());
		}

		public static void ReversePort_Add(string Device, int DevicePort, int HostPort)
		{
			// request reversing from device port to local host port
			IProcessResult Result = RunAdbCommand(Device, "reverse tcp:" + DevicePort.ToString() + " tcp:" + HostPort.ToString());
			Result.DisposeProcess();
		}

		public static void ReversePort_Remove(string Device, int DevicePort)
		{
			// request removal of forwarding from host port
			IProcessResult Result = RunAdbCommand(Device, "reverse --remove tcp:" + DevicePort.ToString());
			Result.DisposeProcess();
		}

		// ------------------ Helpers to deal with packets ------------------ 

		private long Stats_FilesRead = 0;
		private long Stats_FilesWrite = 0;

		private long Stats_TotalBytesReceived = 0;
		private long Stats_TotalBytesSent = 0;

		private long Stats_PayloadBytesReceived = 0;
		private long Stats_PayloadBytesSent = 0;

		private long Stats_CompressedBytesReceived = 0;
		private long Stats_CompressedBytesSent = 0;

		private Stopwatch? Stats_Stopwatch = null;

		public void Stats_Clear(bool bStartTimer = true)
		{
			Stats_FilesRead = 0;
			Stats_FilesWrite = 0;

			Stats_TotalBytesReceived = 0;
			Stats_TotalBytesSent = 0;

			Stats_PayloadBytesReceived = 0;
			Stats_PayloadBytesSent = 0;

			Stats_CompressedBytesReceived = 0;
			Stats_CompressedBytesSent = 0;

			if (bStartTimer)
			{
				Stats_StartStopwatch();
			}
		}

		public void Stats_StartStopwatch()
		{
			Stats_Stopwatch = System.Diagnostics.Stopwatch.StartNew();
		}

		public void Stats_Combine(AndroidFileClient client)
		{
			Stats_FilesRead += client.Stats_FilesRead;
			Stats_FilesWrite += client.Stats_FilesWrite;

			Stats_TotalBytesReceived += client.Stats_TotalBytesReceived;
			Stats_TotalBytesSent += client.Stats_TotalBytesSent;

			Stats_PayloadBytesReceived += client.Stats_PayloadBytesReceived;
			Stats_PayloadBytesSent += client.Stats_PayloadBytesSent;

			Stats_CompressedBytesReceived += client.Stats_CompressedBytesReceived;
			Stats_CompressedBytesSent += client.Stats_CompressedBytesSent;

			client.Stats_Clear(false);
		}

		public void Stats_Report()
		{
			Logger.LogInformation("Total bytes received:    {Stats_TotalBytesReceived}", Stats_TotalBytesReceived);
			Logger.LogInformation("Payload bytes received:  {Stats_PayloadBytesReceived}", Stats_PayloadBytesReceived);
			Logger.LogInformation("Total files read:        {Stats_FilesRead}", Stats_FilesRead);
			Logger.LogInformation(".");
			Logger.LogInformation("Total bytes sent:        {Stats_TotalBytesSent}", Stats_TotalBytesSent);
			Logger.LogInformation("Payload bytes sent:      {Stats_PayloadBytesSent}", Stats_PayloadBytesSent);
			Logger.LogInformation("Total files written:     {Stats_FilesWrite}", Stats_FilesWrite);
			Logger.LogInformation(".");
			Logger.LogInformation("Uncompressed bytes recv: {Stats_CompressedBytesReceived}", Stats_CompressedBytesReceived);
			Logger.LogInformation("Uncompressed bytes sent: {Stats_CompressedBytesSent}", Stats_CompressedBytesSent);
			Logger.LogInformation(".");

			if (Stats_Stopwatch != null)
			{
				Stats_Stopwatch.Stop();

				var ElapsedMs = Stats_Stopwatch.ElapsedMilliseconds;
				double MBPerSec = (double)Stats_TotalBytesSent / ((double)ElapsedMs / 1000.0) / 1024.0 / 1024.0;
				Logger.LogInformation("Actual sent:  {0:N1} MB/s ({Stats_TotalBytesSent} in {2:N3}s)", MBPerSec, Stats_TotalBytesSent, (float)(ElapsedMs / 1000.0));
				MBPerSec = (double)Stats_CompressedBytesSent / ((double)ElapsedMs / 1000.0) / 1024.0 / 1024.0;
				Logger.LogInformation("Uncompressed: {0:N1} MB/s ({Stats_CompressedBytesSent} in {2:N3}s)", MBPerSec, Stats_CompressedBytesSent, (float)(ElapsedMs / 1000.0));
			}
		}

		public void Record_Stop()
		{
			bBlockSend = false;
			if (RecordStream != null)
			{
				RecordStream.Close();
				RecordStream.Dispose();
				RecordStream = null;
			}
			if (RecordFile != null)
			{
				RecordFile.Close();
				RecordFile.Dispose();
				RecordFile = null;
			}
		}

		public bool Record_Begin(string Filename, bool BlockSend = false)
		{
			bBlockSend = BlockSend;
			Record_Stop();

			try
			{
				RecordFile = File.Open(Filename, FileMode.Create, FileAccess.Write);
				try
				{
					RecordStream = new BufferedStream(RecordFile);
				}
				catch (Exception)
				{
					RecordFile.Close();
					RecordFile.Dispose();
					RecordFile = null;
					return false;
				}
			}
			catch (Exception)
			{
				RecordFile = null;
				return false;
			}
			return true;
		}

		public bool Record_Play(string Filepath)
		{
			Boolean Result = false;

			if (ClientSocket == null)
			{
				return Result;
			}
			if (!File.Exists(Filepath))
			{
				return Result;
			}

			using (FileStream fileStream = File.Open(Filepath, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				try
				{
					int bytesRead;
					byte[] buffer = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);
					try
					{
						while ((bytesRead = fileStream.Read(buffer, 0, FILE_BUFFERSIZE)) != 0)
						{
							SocketSend(true, buffer, bytesRead);
						}
					}
					finally
					{
						ArrayPool<byte>.Shared.Return(buffer);
					}
					Result = true;
				}
				catch (Exception e)
				{
					Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
					CloseConnection();
				}
			}
			return Result;
		}

		private int SocketReceive(bool bPayload, byte[] packet)
		{
			int received = 0;
			try
			{
				received = ClientSocket!.Receive(packet);

				Stats_TotalBytesReceived += received;
				if (bPayload)
				{
					Stats_PayloadBytesReceived += received;
				}

				return received;
			}
			catch (Exception ex)
			{
				Logger.LogWarning("Socket receive failed: {ExType}: {Message}", ex.GetType().Name, ex.Message);
			}
			return received;
		}

		private int SocketReceive(bool bPayload, byte[] packet, int readSize)
		{
			int received = ClientSocket!.Receive(packet, readSize, SocketFlags.None);

			Stats_TotalBytesReceived += received;
			if (bPayload)
			{
				Stats_PayloadBytesReceived += received;
			}

			return received;
		}

		// Reads exactly 'size' bytes into packet[offset..] looping over partial TCP deliveries.
		// Returns total bytes read; < size means the socket closed or errored before completion.
		private int SocketReceiveExact(bool bPayload, byte[] packet, int size, int offset = 0)
		{
			int total = 0;
			while (total < size)
			{
				int n;
				try
				{
					n = ClientSocket!.Receive(packet, offset + total, size - total, SocketFlags.None);
				}
				catch (Exception ex)
				{
					Logger.LogWarning("Socket receive error after {Total}/{Size} bytes: {ExType}: {Message}", total, size, ex.GetType().Name, ex.Message);
					break;
				}
				if (n <= 0)
				{
					break;
				}
				Stats_TotalBytesReceived += n;
				if (bPayload)
				{
					Stats_PayloadBytesReceived += n;
				}
				total += n;
			}
			return total;
		}

		public bool Batch_Start()
		{
			if (BatchBuffer != null)
			{
				return false;
			}

			BatchBuffer = new byte[BATCH_BUFFERSIZE];
			BatchBufferIndex = 0;

			return true;
		}

		public bool Batch_Flush()
		{
			if (BatchBuffer == null)
			{
				return false;
			}

			if (BatchBufferIndex > 0)
			{
				int index = 0;
				int remaining = BatchBufferIndex;
				while (remaining > 0)
				{
					int chunk = remaining < BATCH_SENDSIZE ? remaining : BATCH_SENDSIZE;
					int sent = ClientSocket!.Send(BatchBuffer!, index, chunk, SocketFlags.None);
					remaining -= sent;
					index += sent;
				}
				BatchBufferIndex = 0;
			}

			return true;
		}

		public void Batch_Stop()
		{
			Batch_Flush();

			BatchBuffer = null;
			BatchBufferIndex = 0;
		}

		private void Batch_Append(byte[] packet, int writeSize)
		{
			int readOffset = 0;
			while (writeSize > 0)
			{
				int copySize = (BatchBufferIndex + writeSize > BATCH_BUFFERSIZE) ? BATCH_BUFFERSIZE - BatchBufferIndex : writeSize;
				Buffer.BlockCopy(packet, readOffset, BatchBuffer!, BatchBufferIndex, copySize);

				BatchBufferIndex += copySize;
				readOffset += copySize;
				writeSize -= copySize;

				if (BatchBufferIndex == BATCH_BUFFERSIZE)
				{
					Batch_Flush();
				}
			}
		}

		private int SocketSend(bool bPayload, byte[] packet)
		{
			int writeSize = packet.Length;
			int sent = 0;

			if (BatchBuffer != null)
			{
				Batch_Append(packet, writeSize);
				sent = writeSize;
			}
			else if (!bBlockSend)
			{
				int offset = 0;
				int toSend = writeSize;
				try
				{
					while (toSend > 0)
					{
						// M1 fix: was `[.. packet[offset..(offset + toSend)]]` which materialized
						// a fresh byte[] per loop iteration. ReadOnlySpan is zero-alloc and matches
						// the sibling overload below.
						int n = ClientSocket!.Send(new ReadOnlySpan<byte>(packet, offset, toSend), SocketFlags.None);
						if (n <= 0)
						{
							break;
						}
						offset += n;
						toSend -= n;
					}
				}
				catch (SocketException se)
				{
					Logger.LogWarning("Send to {Device} failed ({Code}): {Message}", Device, se.SocketErrorCode, se.Message);
					throw;
				}
				sent = offset;
			}
			else
			{
				sent = writeSize;
			}

			if (RecordStream != null)
			{
				RecordStream.Write(packet);
			}

			Stats_TotalBytesSent += sent;
			if (bPayload)
			{
				Stats_PayloadBytesSent += sent;
			}

			return sent;
		}

		private int SocketSend(bool bPayload, byte[] packet, int writeSize)
		{
			int sent = 0;

			if (BatchBuffer != null)
			{
				Batch_Append(packet, writeSize);
				sent = writeSize;
			}
			else if (!bBlockSend)
			{
				int offset = 0;
				int toSend = writeSize;
				try
				{
					while (toSend > 0)
					{
						int n = ClientSocket!.Send(new ReadOnlySpan<byte>(packet, offset, toSend), SocketFlags.None);
						if (n <= 0)
						{
							break;
						}
						offset += n;
						toSend -= n;
					}
				}
				catch (SocketException se)
				{
					Logger.LogWarning("Send to {Device} failed ({Code}): {Message}", Device, se.SocketErrorCode, se.Message);
					throw;
				}
				sent = offset;
			}
			else
			{
				sent = writeSize;
			}

			if (RecordStream != null)
			{
				RecordStream.Write(packet, 0, writeSize);
			}

			Stats_TotalBytesSent += sent;
			if (bPayload)
			{
				Stats_PayloadBytesSent += sent;
			}

			return sent;
		}

		private byte[] CommandPacket(int Command, long Size)
		{
			byte[] Result = { (byte)(Command & 255),
								(byte)((Command >> 8) & 255),
								(byte)(Size & 255),
								(byte)((Size >> 8) & 255),
								(byte)((Size >> 16) & 255),
								(byte)((Size >> 24) & 255),
								(byte)((Size >> 32) & 255),
								(byte)((Size >> 40) & 255) };
			return Result;
		}

		// Compute how long to wait for the device write-complete acknowledgment.
		// Assumes worst-case 20 MB/s NAND, plus a 30-second safety margin.
		// Small files (e.g. ≤64 KB on WiFi) therefore time out in 30 s rather than 300 s,
		// so the GUI doesn't appear stuck at 100% after a dropped connection.
		private static int WriteAckTimeoutMs(long FileSize)
		{
			return (int)Math.Max(30000, FileSize / (20L * 1024 * 1024) * 1000 + 30000);
		}

		// Read 8 little-endian bytes off the socket. Used for fields like mtime_ms where the
		// 32 GB sanity cap of ResultSize() is inappropriate (any int64 is legitimate).
		private long ReadInt64()
		{
			byte[] Buf = ArrayPool<byte>.Shared.Rent(8);
			try{
				int Got = SocketReceiveExact(false, Buf, 8);
				if (Got != 8)
				{	
					return 0;
				}
				return BinaryPrimitives.ReadInt64LittleEndian(Buf);
			}
			finally
			{
				ArrayPool<byte>.Shared.Return(Buf);
			}
		}

		// Categorize a raw v102+ server error string into a structured ServerError with an
		// actionable suggestion. Used by every failed-operation site to populate LastError
		// and standardize log output. Pattern matching is conservative — unrecognized
		// strings fall through to ServerErrorCategory.Other with the raw message preserved.
		private static ServerError CategorizeServerError(string Operation, string? RawMsg)
		{
			string Raw = RawMsg ?? "";
			string Lower = Raw.ToLowerInvariant();

			if (Lower.Contains("no space") || Lower.Contains("enospc") || Lower.Contains("disk full"))
			{
				return new ServerError(ServerErrorCategory.StorageFull, Operation,
					"device storage is full",
					"free up space on the device (delete old builds, clear app cache) or push to a different partition",
					Raw);
			}
			if (Lower.Contains("permission denied") || Lower.Contains("eacces") || Lower.Contains("access denied"))
			{
				return new ServerError(ServerErrorCategory.AccessDenied, Operation,
					"permission denied on the target path",
					"verify the app package is installed and writable (re-install if needed); check the path is inside the app sandbox (^ext/, ^int/, ^proj/)",
					Raw);
			}
			if (Lower.Contains("file not found") || Lower.Contains("no such file") || Lower.Contains("not a directory") || Lower.Contains("enoent"))
			{
				return new ServerError(ServerErrorCategory.PathNotFound, Operation,
					"the path does not exist on the device",
					"check the path spelling and any '^' prefix; ensure the app has been deployed before pulling its files",
					Raw);
			}
			if (Lower.Contains("invalid mtime") || Lower.Contains("invalid path") || Lower.Contains("einval"))
			{
				return new ServerError(ServerErrorCategory.InvalidArgument, Operation,
					"invalid argument supplied to the server",
					"check the argument values (mtime > 0; path under an allowed prefix)",
					Raw);
			}
			if (Lower.Contains("premature eof") || Lower.Contains("write failed") || Lower.Contains("read failed") || Lower.Contains("io"))
			{
				return new ServerError(ServerErrorCategory.IOError, Operation,
					"I/O failure on the device",
					"retry the operation; if it persists, check device health (low storage, hot CPU, app crashing during operation)",
					Raw);
			}
			return new ServerError(ServerErrorCategory.Other, Operation,
				Raw.Length > 0 ? Raw : "operation failed (no server message)",
				"check device state and retry; if persistent, capture verbose logs via -v",
				Raw);
		}

		// Set LastError for a client-detected (non-server) failure such as connection drop or
		// cancellation. Useful when the failure happens before/after the server has a chance to
		// emit a v102 error string.
		private void SetClientError(ServerErrorCategory Category, string Operation, string Message, string Suggestion)
		{
			SetLastError(new ServerError(Category, Operation, Message, Suggestion, null));
		}

		// Log a categorized error in a consistent format. Always logs at LogError level for
		// real failures (cancellation is logged at LogInformation level since it's user-driven).
		private static void LogCategorizedError(string TargetPath, ServerError Err)
		{
			if (Err.Category == ServerErrorCategory.Cancelled)
			{
				Logger.LogInformation("{Op} {Path}: cancelled by user", Err.Operation, TargetPath);
				return;
			}
			Logger.LogError("{Op} {Path} failed [{Category}]: {Message}. Suggestion: {Suggestion}{Raw}",
				Err.Operation, TargetPath, Err.Category, Err.Message, Err.Suggestion,
				string.IsNullOrEmpty(Err.RawServerMessage) ? "" : $" (server: \"{Err.RawServerMessage}\")");
		}

		// Apply server-provided mtime to a local file. Sentinel: <= 0 means "unknown" — skip.
		// Failures are debug-logged only; the pull is still considered successful.
		private static void ApplyMTime(string DestPath, long MTimeMs)
		{
			if (MTimeMs <= 0)
			{
				return;
			}
			try
			{
				File.SetLastWriteTimeUtc(DestPath,
					DateTimeOffset.FromUnixTimeMilliseconds(MTimeMs).UtcDateTime);
			}
			catch (Exception E)
			{
				Logger.LogDebug("ApplyMTime {Path} failed: {Msg}", DestPath, E.Message);
			}
		}

		private long ResultSize()
		{
			long Result = -1;
			try
			{
				byte[] sizePacket = new byte[8];
				int byteRecv = SocketReceiveExact(false, sizePacket, 8);
				if (byteRecv == 8)
				{
					Result = (long)sizePacket[0] + ((long)sizePacket[1] << 8) + ((long)sizePacket[2] << 16) + ((long)sizePacket[3] << 24) +
							((long)sizePacket[4] << 32) + ((long)sizePacket[5] << 40) + ((long)sizePacket[6] << 48) + ((long)sizePacket[7] << 56);
					if (Result > 32L * 1024L * 1024L * 1024L)
					{
						Logger.LogError("ResultSize: implausible size {Arg0} bytes — protocol error?\n{StackTrace}", Result, Environment.StackTrace);
					}
				}
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		private string? GetStringResult()
		{
			string? Result = null;
			try
			{
				int resultSize = (int)ResultSize();
				if (resultSize > 0)
				{
					byte[] buffer = new byte[resultSize < FILE_BUFFERSIZE ? resultSize : FILE_BUFFERSIZE];

					Result = "";
					long remaining = resultSize;
					while (remaining > 0)
					{
						int readSize = remaining > FILE_BUFFERSIZE ? FILE_BUFFERSIZE : (int)remaining;
						int bytesRecv = SocketReceive(true, buffer, readSize);
						if (bytesRecv <= 0)
						{
							Result = null;
							CloseConnection();
							break;
						}
						remaining -= bytesRecv;
						Result += Encoding.UTF8.GetString(buffer, 0, bytesRecv);
					}
				}
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		private string? GetStringResult(int Command, string Params)
		{
			string? Result = null;

			if (ClientSocket == null)
			{
				return Result;
			}

			byte[] paramMessage = Encoding.UTF8.GetBytes(Params + "\0");
			long paramSize = paramMessage.Length;
			byte[] commandMessage = CommandPacket(Command, paramSize);

			try
			{
				int bytesSent = SocketSend(false, commandMessage);
				bytesSent = SocketSend(false, paramMessage);
				Result = GetStringResult();
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		private bool GetBoolResult(int Command, string Params)
		{
			string? Result = GetStringResult(Command, Params);
			if (Result == null)
			{
				return false;
			}

			return (Result == "true");
		}

		private (bool Success, string? Error) GetBoolResultWithError(int Command, string Params)
		{
			string? result = GetStringResult(Command, Params);
			if (result == null)
			{
				return (false, null);
			}
			int nullIdx = result.IndexOf('\0');
			if (nullIdx < 0)
			{
				return (result == "true", null);
			}
			bool ok = result.Substring(0, nullIdx) == "true";
			return (ok, ok ? null : result.Substring(nullIdx + 1));
		}

		// ------------------ Optimizes destination paths -----------------

		private string OptimizePath(string inPath)
		{
			lock (_baseDirLock)
			{
				string inDir = (Path.GetDirectoryName(inPath) ?? "").Replace("\\", "/") + "/";
				string inFilename = Path.GetFileName(inPath);

				if (inDir == "/")
				{
					return inPath;
				}

				if (LastBaseDir == "")
				{
					LastBaseDir = inDir;
					return inPath;
				}

				// trivial case of same as last base
				if (LastBaseDir == inDir)
				{
					return "^^/" + inFilename;
				}

				// basedir matches start of new path
				if (inDir.StartsWith(LastBaseDir))
				{
					int BaseDirLength = LastBaseDir.Length;
					LastBaseDir = inDir;
					return "^^/" + inDir.Substring(BaseDirLength) + inFilename;
				}

				int startIndex;
				int nextIndex;
				int dropCount;

				// if indir is below basedir, figure out how many directories to drop
				if (LastBaseDir.StartsWith(inDir))
				{
					startIndex = inDir.Length;
					dropCount = 0;
					while ((nextIndex = LastBaseDir.Substring(startIndex).IndexOf('/')) >= 0)
					{
						dropCount++;
						startIndex += nextIndex + 1;
					}
					LastBaseDir = LastBaseDir.Substring(0, inDir.Length);
					return "^-" + dropCount + "/" + inFilename;
				}

				// lastly, see what portion of the two paths match (if any)
				int searchIndex = 0;
				int lastSlash = -1;
				int maxIndex = inDir.Length < LastBaseDir.Length ? inDir.Length : LastBaseDir.Length;
				while (searchIndex < maxIndex && inDir[searchIndex] == LastBaseDir[searchIndex])
				{
					if (inDir[searchIndex] == '/')
					{
						lastSlash = searchIndex;
					}
					searchIndex++;
				}

				if (lastSlash < 1)
				{
					LastBaseDir = inDir;
					return inPath;
				}

				startIndex = lastSlash + 1;
				dropCount = 0;
				while ((nextIndex = LastBaseDir.Substring(startIndex).IndexOf('/')) >= 0)
				{
					dropCount++;
					startIndex += nextIndex + 1;
				}
				LastBaseDir = inDir;
				return "^-" + dropCount + inDir.Substring(lastSlash) + inFilename;
			}
		}

		// ------------------ Interace ------------------ 

		public AndroidFileClient(string inDevice, int inPort = DefaultPort)
		{
			Device = inDevice;
			ServerPort = inPort != 0 ? inPort : DefaultPort;
			HostPort = -1;
		}

		~AndroidFileClient()
		{
			CloseConnection();
		}

		public static int GetDefaultPort()
		{
			return DefaultPort;
		}

		/// <summary>
		/// Returns true if the device screen is off or locked (Asleep/Dozing/Dreaming).
		/// Uses 'dumpsys power' mWakefulness field. Returns false if the check fails.
		/// </summary>
		public static bool IsDeviceSleeping(string Device)
		{
			try
			{
				var result = RunAdbCommand(Device, "shell dumpsys power");
				var match = System.Text.RegularExpressions.Regex.Match(
					result.Output ?? "", @"mWakefulness\s*=\s*(\w+)");
				if (match.Success)
				{
					string state = match.Groups[1].Value;
					return state != "Awake";
				}
			}
			catch (Exception E)
			{
				// Narrowed from `catch {}`: bare catch silently swallows non-CLS exceptions too;
				// we only want managed exceptions here (process spawn / regex / IO). Corrupted-state
				// exceptions (AccessViolation, StackOverflow) are not delivered to managed catches
				// by default in .NET 4+, so this is safe.
				Logger.LogDebug("IsDeviceSleeping check failed for {Device}: {Msg}", Device, E.Message);
			}
			return false;
		}

		public string GetDevice()
		{
			return Device;
		}

		public int GetServerPort()
		{
			return ServerPort;
		}

		/// <summary>Self-test the current connection: handshake (already done), query, free-space,
		/// small write/read/delete roundtrip. Returns a structured report listing each subtest.
		/// Caller is responsible for OpenConnection beforehand (Diagnose does not connect).
		/// All subtests are read/write to a scratch file `^ext/.uaft_diagnose.tmp`; failure of
		/// any subtest is non-destructive (no other device state is touched).</summary>
		public DiagnosisReport Diagnose()
		{
			var Steps = new List<DiagnosisStep>();
			bool AllPass = true;

			// 1. Are we even connected?
			if (ClientSocket == null)
			{
				Steps.Add(new DiagnosisStep("Connection", DiagnosisStatus.Fail,
					"ClientSocket is null — call OpenConnection() before Diagnose()"));
				return new DiagnosisReport(Device, ActiveIPAddress, false, Steps);
			}
			Steps.Add(new DiagnosisStep("Connection", DiagnosisStatus.Pass,
				$"connected; ActiveVersion = {ActiveVersion}"));

			// 2. Server version sanity
			if (ActiveVersion < ServerVersion_WiFiStable)
			{
				Steps.Add(new DiagnosisStep("Version", DiagnosisStatus.Warn,
					$"server is v{ActiveVersion} (pre-v102); FileWrite results are best-effort and silent failures may occur"));
			}
			else
			{
				Steps.Add(new DiagnosisStep("Version", DiagnosisStatus.Pass,
					$"v{ActiveVersion} supports {(ActiveVersion >= ServerVersion_QueryStorage ? "QueryStorage" : "no QueryStorage")}, {(ActiveVersion >= ServerVersion_FileMTime ? "mtime preserve" : "no mtime preserve")}"));
			}

			// 3. Query roundtrip
			try
			{
				string Pkg = Query("^packagename");
				if (string.IsNullOrEmpty(Pkg))
				{
					Steps.Add(new DiagnosisStep("Query", DiagnosisStatus.Fail,
						"Query('^packagename') returned empty — server is not fully initialized"));
					AllPass = false;
				}
				else
				{
					Steps.Add(new DiagnosisStep("Query", DiagnosisStatus.Pass,
						$"package = {Pkg}"));
				}
			}
			catch (Exception E)
			{
				Steps.Add(new DiagnosisStep("Query", DiagnosisStatus.Fail, E.Message));
				AllPass = false;
			}

			// 4. Free space (v103+ only)
			if (ActiveVersion >= ServerVersion_QueryStorage)
			{
				try
				{
					var (Free, Total) = QueryStorage("^ext/");
					if (Free < 0 || Total < 0)
					{
						Steps.Add(new DiagnosisStep("FreeSpace", DiagnosisStatus.Warn,
							"QueryStorage returned -1 — server could not determine free space"));
					}
					else
					{
						long FreeMB = Free / (1024 * 1024);
						long TotalMB = Total / (1024 * 1024);
						DiagnosisStatus Status = FreeMB < 100 ? DiagnosisStatus.Warn : DiagnosisStatus.Pass;
						Steps.Add(new DiagnosisStep("FreeSpace", Status,
							$"{FreeMB} MB free of {TotalMB} MB on ^ext/{(Status == DiagnosisStatus.Warn ? " — low!" : "")}"));
					}
				}
				catch (Exception E)
				{
					Steps.Add(new DiagnosisStep("FreeSpace", DiagnosisStatus.Fail, E.Message));
					AllPass = false;
				}
			}
			else
			{
				Steps.Add(new DiagnosisStep("FreeSpace", DiagnosisStatus.Warn,
					$"v{ActiveVersion} server does not support QueryStorage (need v{ServerVersion_QueryStorage}+)"));
			}

			// 5. Small write+read+delete roundtrip — catches silent-failure modes and verifies
			// that the destination filesystem is writable. Scratch path is in ^ext/ to avoid
			// touching app-state directories.
			const string ScratchPath = "^ext/.uaft_diagnose.tmp";
			try
			{
				bool Wrote = FileWriteString("diagnose-ok", ScratchPath);
				if (!Wrote)
				{
					var Err = LastError;
					Steps.Add(new DiagnosisStep("RoundTrip", DiagnosisStatus.Fail,
						$"write to {ScratchPath} failed: {(Err != null ? Err.Message : "unknown")}"));
					AllPass = false;
				}
				else
				{
					string? Read = FileReadString(ScratchPath);
					if (Read != "diagnose-ok")
					{
						Steps.Add(new DiagnosisStep("RoundTrip", DiagnosisStatus.Fail,
							$"read back from {ScratchPath} returned \"{Read}\" — expected \"diagnose-ok\""));
						AllPass = false;
					}
					else
					{
						Steps.Add(new DiagnosisStep("RoundTrip", DiagnosisStatus.Pass,
							"wrote, read, and matched a scratch file"));
					}
					FileDelete(ScratchPath, out _); // best-effort cleanup
				}
			}
			catch (Exception E)
			{
				Steps.Add(new DiagnosisStep("RoundTrip", DiagnosisStatus.Fail, E.Message));
				AllPass = false;
			}

			// Aggregate: any FAIL makes overall fail; WARN alone is still OK
			foreach (var S in Steps)
			{
				if (S.Status == DiagnosisStatus.Fail)
				{
					AllPass = false;
				}
			}
			return new DiagnosisReport(Device, ActiveIPAddress, AllPass, Steps);
		}

		/// <summary>Render a DiagnosisReport into a readable multi-line string. Caller may log
		/// the result directly or include it in a bug-report attachment.
		/// Delegates to DiagnosisFormatter.Format in Common/ for shared output format.</summary>
		public static string FormatDiagnosis(DiagnosisReport Report)
		{
			return DiagnosisFormatter.Format(Report);
		}

		public void SetActive(String PackageName, String Token, String Address)
		{
			ActivePackageName = PackageName;
			ActiveToken = Token;
			ActiveIPAddress = Address;
		}

		public bool OpenConnection(String Address = "127.0.0.1", bool ReuseExistingForward = false)
		{
			int UsePort = ServerPort;
			if (Address == null || Address == "")
			{
				Address = "127.0.0.1";
			}
			if (Address == "127.0.0.1")
			{
				HostPort = ReuseExistingForward ? ForwardPort_FindOrAdd(Device, ServerPort) : ForwardPort_Add(Device, ServerPort);
				if (HostPort == -1)
				{
					Logger.LogWarning("Cannot connect to {Device}: port forwarding failed for port {ServerPort}. Is the device connected via USB? Try: `adb devices`", Device, ServerPort);
					LogConnectionDiagnostics(Address, ServerPort);
					SetClientError(ServerErrorCategory.ConnectionLost, "OpenConnection",
						$"port forwarding to {Device}:{ServerPort} failed",
						"verify device is visible (`adb devices`) and authorized; try `adb kill-server && adb start-server`");
					return false;
				}
				UsePort = HostPort;
			}

			// create TCP/IP socket
			try
			{
				IPAddress ipAddr = IPAddress.Parse(Address);
				IPEndPoint localEndPoint = new IPEndPoint(ipAddr, UsePort);

				// create TCP/IP socket
				ClientSocket = new Socket(ipAddr.AddressFamily, SocketType.Stream, ProtocolType.Tcp);
				ClientSocket.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.KeepAlive, true);
				// Tune keep-alive: idle=30s, interval=5s on Windows (OS defaults are ~2 hours)
				if (System.Runtime.InteropServices.RuntimeInformation.IsOSPlatform(System.Runtime.InteropServices.OSPlatform.Windows))
				{
					byte[] KeepAliveValues = new byte[12];
					System.BitConverter.GetBytes(1u).CopyTo(KeepAliveValues, 0);      // enable
					System.BitConverter.GetBytes(30000u).CopyTo(KeepAliveValues, 4);  // idle ms
					System.BitConverter.GetBytes(5000u).CopyTo(KeepAliveValues, 8);   // interval ms
					ClientSocket.IOControl(System.Net.Sockets.IOControlCode.KeepAliveValues, KeepAliveValues, null);
				}

				// Connect with a 10-second timeout and up to 3 attempts with backoff
				bool Connected = false;
				for (int ConnectAttempt = 0; ConnectAttempt < 3; ConnectAttempt++)
				{
					if (ConnectAttempt > 0)
					{
						Thread.Sleep(ConnectAttempt * 1000);
						Logger.LogInformation("Retrying connection to {Address}:{Port} (attempt {N}/3)...", Address, UsePort, ConnectAttempt + 1);
					}
					IAsyncResult ConnectResult = ClientSocket.BeginConnect(localEndPoint, null, null);
					Connected = ConnectResult.AsyncWaitHandle.WaitOne(TimeSpan.FromSeconds(10));
					if (Connected)
					{
						ClientSocket.EndConnect(ConnectResult);
						break;
					}
				}
				if (!Connected)
				{
					ClientSocket.Close();
					ClientSocket = null;
					Logger.LogWarning("Connection to {Address}:{Port} timed out after 3 attempts", Address, UsePort);
					LogConnectionDiagnostics(Address, UsePort);
					SetClientError(ServerErrorCategory.ConnectionLost, "OpenConnection",
						$"connection to {Address}:{UsePort} timed out",
						"check ADB visibility (`adb devices`) and that the file server is running on the device");
					return false;
				}
				ClientSocket.NoDelay = true;
				ClientSocket.SendBufferSize = SOCKET_SENDBUFFER;
				ClientSocket.ReceiveBufferSize = SOCKET_READBUFFER;
				ClientSocket.SendTimeout = 30000;

				Stats_Clear();
				lock (_baseDirLock)
				{
					LastBaseDir = "";
				}

				int bytesSent = SocketSend(false, CommandPacket(Command_Info, 2));
				byte[] clientVersionBytes = new byte[] { (byte)(ServerVersion_Max & 0xFF), (byte)(ServerVersion_Max >> 8) };
				bytesSent = SocketSend(false, clientVersionBytes);

				ClientSocket.ReceiveTimeout = 3000;

				byte[] sizePacket = new byte[8];
				int bytesRecv = SocketReceiveExact(false, sizePacket, 8);
				if (bytesRecv == 8)
				{
					ClientSocket.ReceiveTimeout = 30000;

					int resultSize = sizePacket[0] + (sizePacket[1] << 8) + (sizePacket[2] << 16) + (sizePacket[3] << 24) +
									(sizePacket[4] << 32) + (sizePacket[5] << 40) + (sizePacket[6] << 48) + (sizePacket[7] << 56);
					byte[] message = new byte[resultSize];
					bytesRecv = SocketReceiveExact(false, message, resultSize);
					if (bytesRecv == resultSize)
					{
						int version = message[0] + (message[1] << 8);
						if (version > ServerVersion_Max)
						{
							Logger.LogError("Server version {ServerVer} on {Device} is newer than this client supports (max {MaxVer}). Please update UnrealAndroidFileTool.",
								version, Device, ServerVersion_Max);
							CloseConnection();
							return false;
						}
						if (version < ServerVersion_Min)
						{
							Logger.LogError("Server version {ServerVer} on {Device} is too old for this client (min {MinVer}).",
								version, Device, ServerVersion_Min);
							CloseConnection();
							return false;
						}
						ActiveVersion = version;
						string ConnType = (Address == "127.0.0.1") ? "USB" : "WiFi";
						if (version < ServerVersion_Max)
						{
							Logger.LogInformation("Connected to RemoteFileManager ({ConnType}, server v{ServerVer}, client supports up to v{MaxVer}; some features unavailable)",
								ConnType, version, ServerVersion_Max);
						}
						else
						{
							Logger.LogInformation("Connected to RemoteFileManager ({ConnType})", ConnType);
						}
						// v101 baseline servers omit the v102+ FileWrite/FileWriteCompressed result-size + error string,
						// so the host has no way to detect a failed push (e.g. ENOSPC, permission denied) — it returns
						// true regardless. Surface this once per connection so operators know push results are advisory.
						if (version < ServerVersion_WiFiStable)
						{
							Logger.LogWarning("Server is v{ServerVer} (pre-v102): FileWrite/FileWriteCompressed result is best-effort; silent failures (e.g. ENOSPC, permission denied) may go undetected on this connection.",
								version);
						}
						// Health probe: a successful handshake doesn't guarantee the server is fully
						// functional. Some failure modes (e.g. server thread crashed but socket still
						// accepted, package partially initialised) only surface on the first real
						// operation. Do a short query here to fail-fast on a degraded server.
						string DefaultDir = Query("^^");
						if (string.IsNullOrEmpty(DefaultDir))
						{
							SetClientError(ServerErrorCategory.ConnectionLost, "OpenConnection (health probe)",
								"server handshake succeeded but '^^' query returned empty",
								"the app's file server thread may have crashed during init; check logcat for the package and restart the app");
							Logger.LogWarning("Health probe failed on {Device}: server is responding to handshake but not to queries. Closing connection.", Device);
							LogConnectionDiagnostics(Address, UsePort);
							CloseConnection();
							return false;
						}
						SetBaseDir(DefaultDir);
						string CompCaps = Query("^compression");
						_SupportedCompression = (string.IsNullOrEmpty(CompCaps) || CompCaps == "Invalid") ? "" : CompCaps;
						return true;
					}
				}
				else
				{
					Logger.LogWarning("No response from RemoteFileManager on {Device} during handshake: received {BytesRecv}/8 bytes (server may be slow or not running)", Device, bytesRecv);
				}

				CloseConnection();
				return false;
			}
			catch (ArgumentNullException ane)
			{
				Logger.LogWarning("ArgumentNullException: {Arg0}", ane.ToString());
			}
			catch (SocketException se)
			{
				if (se.SocketErrorCode == SocketError.ConnectionRefused)
				{
					// server not listening — normal polling scenario, don't spam
				}
				else
				{
					Logger.LogWarning("Connection to {Device} failed ({Code}): {Message}", Device, se.SocketErrorCode, se.Message);
				}
			}
			catch (Exception e)
			{
				Logger.LogWarning("OpenConnection failed: {Arg0}", e.ToString());
			}

			if (ClientSocket != null)
			{
				ClientSocket.Dispose();
				ClientSocket = null;
			}
			if (HostPort != -1)
			{
				ForwardPort_Remove(Device, HostPort);
				HostPort = -1;
			}
			return false;
		}

		public static string Logcat(string Device, string Options, int Timeout = 0, ShellOutputCallbackType? InCallback = null, object? InCallbackData = null)
		{
			return adb.Shell(Device, "export ANDROID_LOG_TAGS=; exec logcat " + Options, Timeout, InCallback, InCallbackData);
		}

		public static string GetLastLogcatTime(string Device)
		{
			string LogcatResult = Logcat(Device, "-t 1 -v monotonic");
			string Result = "0.000";
			foreach (string Line in LogcatResult.Split('\n'))
			{
				string Trimmed = Line.TrimStart();
				if (string.IsNullOrWhiteSpace(Trimmed) || !char.IsDigit(Trimmed[0]))
				{
					continue;
				}
				int SpaceIndex = Trimmed.IndexOf(' ');
				int TabIndex = Trimmed.IndexOf('\t');
				if (SpaceIndex > 0 && TabIndex > 0)
				{
					Result = Trimmed.Substring(0, Math.Min(SpaceIndex, TabIndex));
				}
				else if (SpaceIndex > 0)
				{
					Result = Trimmed.Substring(0, SpaceIndex);
				}
				else if (TabIndex > 0)
				{
					Result = Trimmed.Substring(0, TabIndex);
				}
			}
			return Result;
		}

		private class WaitCallbackData
		{
			public double AfterTime;
			public string WaitForLine;
			public string MessageBuffer;

			public WaitCallbackData(double InAfterTime, string InWaitForLine)
			{
				AfterTime = InAfterTime;
				WaitForLine = InWaitForLine;
				MessageBuffer = "";
			}

			public bool CheckForLine(string InNewData)
			{
				// incoming data may not be a complete line so always append the new data
				MessageBuffer += InNewData;

				// check if we now have the search line
				while (true)
				{
					int WaitLineIndex = MessageBuffer.IndexOf(WaitForLine);
					if (WaitLineIndex < 0)
					{
						// stop if not found
						break;
					}
	
					// done if don't care about time
					if (AfterTime < 0.0)
					{
						MessageBuffer = "";
						return true;
					}

					// get from beginning of line with the match
					string Trimmed = MessageBuffer.Substring(0, WaitLineIndex);
					int EOLIndex = Trimmed.LastIndexOf("\n");
					if (EOLIndex >= 0)
					{
						Trimmed = Trimmed.Substring(EOLIndex + 1);
					}

					// keep only past this found line for next iteration
					MessageBuffer = MessageBuffer.Substring(WaitLineIndex + 1);
					int FirstLineIndex = MessageBuffer.IndexOf('\n');
					if (FirstLineIndex >= 0)
					{
						MessageBuffer = MessageBuffer.Substring(FirstLineIndex + 1);
					}

					// parse the time
					string Result = "0.000";
					Trimmed = Trimmed.TrimStart();
					if (string.IsNullOrWhiteSpace(Trimmed) || !char.IsDigit(Trimmed[0]))
					{
						continue;
					}

					int SpaceIndex = Trimmed.IndexOf(' ');
					int TabIndex = Trimmed.IndexOf('\t');
					if (SpaceIndex > 0 && TabIndex > 0)
					{
						Result = Trimmed.Substring(0, Math.Min(SpaceIndex, TabIndex));
					}
					else if (SpaceIndex > 0)
					{
						Result = Trimmed.Substring(0, SpaceIndex);
					}
					else if (TabIndex > 0)
					{
						Result = Trimmed.Substring(0, TabIndex);
					}

					double LineTime = 0.0;
					if (Double.TryParse(Result, out LineTime))
					{
						if (LineTime > AfterTime)
						{
//								Console.WriteLine("GOT IT at: " + LineTime);
							MessageBuffer = "";
							return true;
						}
					}
				}

				// drop old lines to keep the search faster and free memory
				int LastLineIndex = MessageBuffer.LastIndexOf('\n');
				if (LastLineIndex >= 0)
				{
					MessageBuffer = MessageBuffer.Substring(LastLineIndex + 1);
				}

				return false;
			}
		}

		private static bool LogcatWaitCallback(object? InData, string Message)
		{
			// Pattern-match guards against both null and wrong-typed InData; the previous
			// `(WaitCallbackData?)InData` cast + `!` only suppressed the compiler warning
			// and would throw NullReferenceException at runtime if InData was actually null.
			if (InData is not WaitCallbackData WorkData)
			{
				Logger.LogDebug("LogcatWaitCallback: InData was null or unexpected type; stopping shell");
				return false;
			}
			return !WorkData.CheckForLine(Message);
		}

		public static bool WaitForLogcat(string Device, string Options, string Line, int Timeout, double AfterTime = -1.0)
		{
			WaitCallbackData WorkData = new WaitCallbackData(AfterTime, Line);

			string Result = Logcat(Device, Options, Timeout, LogcatWaitCallback, (object)WorkData);
			return Result != "TIMEOUT";
		}

		public static List<string> GetInstalledReceivers(string Device)
		{
			List<string> Result = new List<string>();

			String InstalledResult = adb.Shell(Device, "cmd package query-receivers --components -a com.epicgames.unreal.RemoteFileManager.intent.COMMAND");
			if (InstalledResult.Contains("not found") || InstalledResult.Contains("FAIL"))
			{
				InstalledResult = adb.Shell(Device, "dumpsys package");
				bool bFoundReceiver = false;
				foreach (string Line in InstalledResult.Split('\n'))
				{
					if (!bFoundReceiver)
					{
						if (Line.Contains("com.epicgames.unreal.RemoteFileManager.intent.COMMAND:"))
						{
							bFoundReceiver = true;
						}
					}
					else
					{
						int SlashIndex = Line.IndexOf("/com.epicgames.unreal.RemoteFileManagerReceiver");
						if (SlashIndex > 0)
						{
							int StartIndex = Line.LastIndexOf(' ');
							if (StartIndex >= 0)
							{
								Result.Add(Line.Substring(StartIndex + 1, SlashIndex - StartIndex - 1));
							}
						}
						else if (Line.IndexOf(":") > 0)
						{
							break;
						}
					}
				}
				return Result;
			}
			foreach (string Line in InstalledResult.Split('\n'))
			{
				int SlashIndex = Line.IndexOf('/');
				if (SlashIndex > 0 && (Line.Substring(SlashIndex + 1) == "com.epicgames.unreal.RemoteFileManagerReceiver"))
				{
					Result.Add(Line.Substring(0, SlashIndex));
				}
			}
			return Result;
		}

		public static List<string> GetInstalledActivities(string Device)
		{
			List<string> Result = new List<string>();

			String InstalledResult = adb.Shell(Device, "cmd package query-activities --components -a com.epicgames.unreal.RemoteFileManager.intent.COMMAND2");
			if (InstalledResult.Contains("not found") || InstalledResult.Contains("FAIL"))
			{
				InstalledResult = adb.Shell(Device, "dumpsys package");
				bool bFoundActivity = false;
				foreach (string Line in InstalledResult.Split('\n'))
				{
					if (!bFoundActivity)
					{
						if (Line.Contains("com.epicgames.unreal.RemoteFileManager.intent.COMMAND2:"))
						{
							bFoundActivity = true;
						}
					}
					else
					{
						int SlashIndex = Line.IndexOf("/com.epicgames.unreal.RemoteFileManagerActivity");
						if (SlashIndex > 0)
						{
							int StartIndex = Line.LastIndexOf(' ');
							if (StartIndex >= 0)
							{
								Result.Add(Line.Substring(StartIndex + 1, SlashIndex - StartIndex - 1));
							}
						}
						else if (Line.IndexOf(":") > 0)
						{
							break;
						}
					}
				}
				return Result;
			}
			foreach (string Line in InstalledResult.Split('\n'))
			{
				int SlashIndex = Line.IndexOf('/');
				if (SlashIndex > 0 && (Line.Substring(SlashIndex + 1) == "com.epicgames.unreal.RemoteFileManagerActivity"))
				{
					Result.Add(Line.Substring(0, SlashIndex));
				}
			}
			return Result;
		}

		public static List<string> GetInstalledPackages(string Device)
		{
			// Run both fast queries; if either needs dumpsys fallback, fetch it once and share
			string ReceiversResult = adb.Shell(Device, "cmd package query-receivers --components -a com.epicgames.unreal.RemoteFileManager.intent.COMMAND");
			string ActivitiesResult = adb.Shell(Device, "cmd package query-activities --components -a com.epicgames.unreal.RemoteFileManager.intent.COMMAND2");

			bool ReceiversFast = !ReceiversResult.Contains("not found") && !ReceiversResult.Contains("FAIL");
			bool ActivitiesFast = !ActivitiesResult.Contains("not found") && !ActivitiesResult.Contains("FAIL");

			List<string> Result = new List<string>();

			if (!ReceiversFast || !ActivitiesFast)
			{
				// At least one fast query failed  14 fetch dumpsys package once and share
				string Dump = adb.Shell(Device, "dumpsys package");

				if (!ReceiversFast)
				{
					bool bFoundReceiver = false;
					foreach (string Line in Dump.Split('\n'))
					{
						if (!bFoundReceiver)
						{
							if (Line.Contains("com.epicgames.unreal.RemoteFileManager.intent.COMMAND:"))
							{
								bFoundReceiver = true;
							}
						}
						else
						{
							int SlashIndex = Line.IndexOf("/com.epicgames.unreal.RemoteFileManagerReceiver");
							if (SlashIndex > 0)
							{
								int StartIndex = Line.LastIndexOf(' ');
								if (StartIndex >= 0)
								{
									string Pkg = Line.Substring(StartIndex + 1, SlashIndex - StartIndex - 1);
									if (!Result.Contains(Pkg))
									{
										Result.Add(Pkg);
									}
								}
							}
							else if (Line.IndexOf(":") > 0)
							{
								break;
							}
						}
					}
				}

				if (!ActivitiesFast)
				{
					bool bFoundActivity = false;
					foreach (string Line in Dump.Split('\n'))
					{
						if (!bFoundActivity)
						{
							if (Line.Contains("com.epicgames.unreal.RemoteFileManager.intent.COMMAND2:"))
							{
								bFoundActivity = true;
							}
						}
						else
						{
							int SlashIndex = Line.IndexOf("/com.epicgames.unreal.RemoteFileManagerActivity");
							if (SlashIndex > 0)
							{
								int StartIndex = Line.LastIndexOf(' ');
								if (StartIndex >= 0)
								{
									string Pkg = Line.Substring(StartIndex + 1, SlashIndex - StartIndex - 1);
									if (!Result.Contains(Pkg))
									{
										Result.Add(Pkg);
									}
								}
							}
							else if (Line.IndexOf(":") > 0)
							{
								break;
							}
						}
					}
				}
			}

			if (ReceiversFast)
			{
				foreach (string Line in ReceiversResult.Split('\n'))
				{
					int SlashIndex = Line.IndexOf('/');
					if (SlashIndex > 0 && Line.Substring(SlashIndex + 1).Trim() == "com.epicgames.unreal.RemoteFileManagerReceiver")
					{
						string Pkg = Line.Substring(0, SlashIndex).Trim();
						if (!Result.Contains(Pkg))
						{
							Result.Add(Pkg);
						}
					}
				}
			}
			if (ActivitiesFast)
			{
				foreach (string Line in ActivitiesResult.Split('\n'))
				{
					int SlashIndex = Line.IndexOf('/');
					if (SlashIndex > 0 && Line.Substring(SlashIndex + 1).Trim() == "com.epicgames.unreal.RemoteFileManagerActivity")
					{
						string Pkg = Line.Substring(0, SlashIndex).Trim();
						if (!Result.Contains(Pkg))
						{
							Result.Add(Pkg);
						}
					}
				}
			}

			return Result;
		}

		public static bool GetListenStatus_netstat(string Device, int Port, out bool bHaveApp, out bool bUSB, out bool bWifi, out string WifiAddress)
		{
			bUSB = false;
			bWifi = false;
			WifiAddress = "";

			string Search = ":" + Port;
			string netstatResult = adb.Shell(Device, "netstat -atn");
			if (netstatResult.Contains("not found") || netstatResult.Contains("FAIL"))
			{
				bHaveApp = false;
				return false;
			}
			bHaveApp = true;
			foreach (string Line in netstatResult.Split('\n'))
			{
				if (Line.Contains("LISTEN") && Line.Contains(Search))
				{
					String[] parts = Line.Split(new char[0], StringSplitOptions.RemoveEmptyEntries);
					if (parts.Length > 3 && parts[3].EndsWith(Search))
					{
						int SearchIndex = parts[3].LastIndexOf(Search);
						string LineIP = parts[3].Substring(0, SearchIndex);
						if (LineIP.Contains("127.0.0.1"))
						{
							bUSB = true;
						}
						else
						{
							bWifi = true;
							// ip address is partial so don't try to parse it
						}
					}
				}
			}
			return true;
		}

		public static bool GetListenStatus_ss(string Device, int Port, out bool bHaveApp, out bool bUSB, out bool bWifi, out string WifiAddress)
		{
			bUSB = false;
			bWifi = false;
			WifiAddress = "";

			string Search = ":" + Port;
			string ssResult = adb.Shell(Device, "ss -ta");
			if (ssResult.Contains("not found") || ssResult.Contains("FAIL"))
			{
				bHaveApp = false;
				return false;
			}
			bHaveApp = true;
			bool bConnectionsPresent = false;
			bool bFirstLine = true;
			foreach (string Line in ssResult.Split('\n', StringSplitOptions.RemoveEmptyEntries))
			{
				if (bFirstLine)
				{
					bFirstLine = false;
					continue;
				}
				if (Line.Contains("Permission denied"))
				{
					continue;
				}
				bConnectionsPresent = true;
				if (Line.Contains("LISTEN") && Line.Contains(Search))
				{
					String[] parts = Line.Split(new char[0], StringSplitOptions.RemoveEmptyEntries);
					if (parts.Length > 3 && parts[3].EndsWith(Search))
					{
						// either ip:port or [*]:port
						int SearchIndex = parts[3].LastIndexOf(Search);
						string LineIP = parts[3].Substring(0, SearchIndex);
						if (LineIP.StartsWith("["))
						{
							// handle [*:ip]:port or [ip]:port
							SearchIndex = LineIP.LastIndexOf(":");
							if (SearchIndex > 0)
							{
								LineIP = LineIP.Substring(SearchIndex + 1, LineIP.Length - SearchIndex - 2);
							}
							else
							{
								LineIP = LineIP.Substring(1, LineIP.Length - 2);
							}
						}
						if (LineIP == "127.0.0.1")
						{
							bUSB = true;
						}
						else
						{
							WifiAddress = LineIP;
							bWifi = true;
						}
					}
				}
			}

			return bConnectionsPresent;
		}

		public static bool GetListenStatus(string Device, int Port, out bool bUSB, out bool bWifi, out string WifiAddress)
		{
			bUSB = false;
			bWifi = false;
			WifiAddress = "";

			if (LastListenDevice != Device)
			{
				// reset availability of commands if different device
				LastListenDevice = Device;
				bHave_ss = true;
				bHave_netstat = true;
			}

			// try ss first and remember if available for next time
			if (bHave_ss)
			{
				if (GetListenStatus_ss(Device, Port == 0 ? DefaultPort : Port, out bHave_ss, out bUSB, out bWifi, out WifiAddress))
				{
					return true;
				}
				if (!bHave_ss)
				{
					Logger.LogInformation("GetListenStatus: 'ss' not available on device, falling back to netstat.");
				}
			}

			// next fall back to netstat and remember if available for next time
			if (bHave_netstat)
			{
				if (GetListenStatus_netstat(Device, Port == 0 ? DefaultPort : Port, out bHave_netstat, out bUSB, out bWifi, out WifiAddress))
				{
					return true;
				}
				if (!bHave_netstat)
				{
					Logger.LogInformation("GetListenStatus: 'netstat' not available on device, cannot determine listen status.");
				}
			}

			// neither available so cannot determine listen status
			return false;
		}

		private static string CurrentAndroidSDKLevelDevice = "";
		private static int CurrentAndroidSDKLevel = -1;

		private static int GetDeviceAndroidSDKLevel(string Device)
		{
			if (CurrentAndroidSDKLevelDevice != Device || CurrentAndroidSDKLevel == -1)
			{
				string Result = adb.Shell(Device, "getprop ro.build.version.sdk");
				if (int.TryParse(Result.Trim(), out CurrentAndroidSDKLevel))
				{
					CurrentAndroidSDKLevelDevice = Device;
				}
			}
			return CurrentAndroidSDKLevel;
		}

		private static bool ActivityManagerSendAndWait(string Device, string PackageName, string Arguments)
		{
			// am start -W seems to work past Android 10 reliably (but use a timeout just in case)
			if (GetDeviceAndroidSDKLevel(Device) > 29)
			{
				string AmResult = adb.Shell(Device, "am start -W -a com.epicgames.unreal.RemoteFileManager.intent.COMMAND2 -n " + PackageName + "/com.epicgames.unreal.RemoteFileManagerActivity " + Arguments, 1500);
				if (AmResult.Contains("Error"))
				{
					Logger.LogWarning("am start returned an error for {PackageName}: {Output}", PackageName, AmResult.Trim());
				}
				return true;
			}

			// need to monitor logcat for response from receiver (with timeout)
			string LastTime = GetLastLogcatTime(Device);
			double LastTimeValue = 0.0;
			Double.TryParse(LastTime, out LastTimeValue);
//			Console.WriteLine("Sending " + Arguments + " to " + PackageName + " at " + LastTime);

			string AmResultLegacy = adb.Shell(Device, "am start -a com.epicgames.unreal.RemoteFileManager.intent.COMMAND2 -n " + PackageName + "/com.epicgames.unreal.RemoteFileManagerActivity " + Arguments);
			if (AmResultLegacy.Contains("Error"))
			{
				Logger.LogWarning("am start returned an error for {PackageName}: {Output}", PackageName, AmResultLegacy.Trim());
			}

//			Stopwatch stopwatch = System.Diagnostics.Stopwatch.StartNew();
			bool retval = WaitForLogcat(Device, "-v monotonic -s UEFS", "package = " + PackageName, 2500, LastTimeValue);
//			stopwatch.Stop();
//			Console.WriteLine("Time: " + (double)stopwatch.ElapsedMilliseconds / 1000.0);
			return retval;
		}

		public static bool StopAnyServers(string Device, int Port, bool bWaitForStop = true)
		{
			// get a list of installed receivers and verify package is available first
			List<string> InstalledReceivers = GetInstalledReceivers(Device);

			// deal with stopping all client servers if requested
			bool bDidSendStops = false;
			foreach (string Receiver in InstalledReceivers)
			{
				bDidSendStops = true;
				adb.Shell(Device, "am broadcast -a com.epicgames.unreal.RemoteFileManager.intent.COMMAND -n " + Receiver + "/com.epicgames.unreal.RemoteFileManagerReceiver -e cmd stop");
			}

			// get a list of installed activities and verify package is available first
			List<string> InstalledActivities = GetInstalledActivities(Device);
			foreach (string Activity in InstalledActivities)
			{
				bDidSendStops = true;
				ActivityManagerSendAndWait(Device, Activity, "-e cmd stop");
			}

			// it can take up to 2 seconds for running servers to terminate so check if any binds to port are still active
			if (bDidSendStops && bWaitForStop)
			{
				// we will try ss first, but it may not be available
				bool bUSB;
				bool bWifi;
				string WifiAddress;

				if (GetListenStatus(Device, Port, out bUSB, out bWifi, out WifiAddress))
				{
					// Wait for USB listener to terminate (up to 10 seconds, then give up).
					// WiFi listener is ignored here: a crashed v101 server leaks its WiFi ServerSocket
					// (GC eventually reclaims it), but that doesn't block USB startup. The new server's
					// WiFi bind will simply fail if the port is still taken, which is non-fatal.
					long StartTime = DateTimeOffset.Now.ToUnixTimeSeconds();
					while (bUSB)
					{
						GetListenStatus(Device, Port, out bUSB, out bWifi, out WifiAddress);
						if (DateTimeOffset.Now.ToUnixTimeSeconds() - StartTime > 9)
						{
							// USB listener still active and won't terminate
							return false;
						}
						Thread.Sleep(100);
					}
				}
				else
				{
					// command not available so will just need to wait 2 seconds to be sure
					Thread.Sleep(2000);
				}
			}

			return true;
		}

		public bool StartServer(string PackageName, string Token = "", string IPAddress = "127.0.0.1", bool bStopAnyServers = true)
		{
			// already connected?
			if (ClientSocket != null)
			{
				return true;
			}

			bool bIsUSB = (IPAddress == null || IPAddress == "" || IPAddress == "127.0.0.1");

			// deal with stopping all servers if requested
			if (bStopAnyServers)
			{
				if (!StopAnyServers(Device, ServerPort, true))
				{
					// there are still binds active that won't terminate so can't start a new one
					return false;
				}
			}

			/*
			// get a list of installed clients and verify package is available (up to 6 seconds)
			int tries = 60;
			List<string> InstalledReceivers = GetInstalledReceivers(Device);
			if (!InstalledReceivers.Contains(PackageName))
			{
				// if this was called right after installed the receiver may not be registered yet, wait and try again
				bool bFound = false;
				while (tries-- > 0)
				{
					Thread.Sleep(100);

					InstalledReceivers = GetInstalledReceivers(Device);
					if (InstalledReceivers.Contains(PackageName))
					{
						bFound = true;
						break;
					}
				}
				if (!bFound)
				{
					Logger.LogInformation("Did not find package with receiver");
					return false;
				}
			}
			*/

			// get a list of installed clients and verify package is available (up to 6 seconds)
			int tries = 60;
			List<string> InstalledActivities = GetInstalledActivities(Device);
			if (!InstalledActivities.Contains(PackageName))
			{
				// if this was called right after installed the activity may not be registered yet, wait and try again
				bool bFound = false;
				while (tries-- > 0)
				{
					Thread.Sleep(100);

					InstalledActivities = GetInstalledActivities(Device);
					if (InstalledActivities.Contains(PackageName))
					{
						bFound = true;
						break;
					}
				}
				if (!bFound)
				{
					Logger.LogWarning("Package '{PackageName}' not found in installed activities after 6 seconds — is the app installed and does it include the AFS activity?", PackageName);
					return false;
				}
			}

			// try to retrieve token if not provided
			if (Token == "")
			{
				// try asking AFS to write the file; we do this instead of just checking for file since an update could have changed the token
				ActivityManagerSendAndWait(Device, PackageName, "-e cmd init");

				// this will only work if debuggable - try to retrieve the file contents
				String CatResult = adb.Shell(Device, "run-as " + PackageName+" cat files/afs.cache");
				if (CatResult.Contains("not debuggable"))
				{
					Logger.LogInformation("Package is not debuggable; assuming token not required.");
				}
				else if (!CatResult.Contains("No such file or directory"))
				{
					Token = CatResult;
				}
				else
				{
					Logger.LogInformation("Did not retrieve a token; assuming not required.");
				}
			}

			// retries up to 8 seconds to start and see listener ready
			tries = 40;
			bool bUSB;
			bool bWifi;
			string WifiAddress;
			
			// only include -e Token if non-empty
			String StartRequestParams = "-e cmd start" + (Token == "" ? "" : " -e token " + Token) + " -ei port " + ServerPort;

			// sent start request (won't do anything if already started)
			ActivityManagerSendAndWait(Device, PackageName, StartRequestParams);

			// see if we can check listen status
			if (GetListenStatus(Device, ServerPort, out bUSB, out bWifi, out WifiAddress))
			{
				while (tries-- > 0)
				{
					// try to connect if requested server is listening
					if ((bUSB && bIsUSB) || (bWifi && !bIsUSB))
					{
						if (OpenConnection(IPAddress ?? "127.0.0.1"))
						{
							// remember if needed to reestablish connection for retries
							ActivePackageName = PackageName;
							ActiveToken = Token;
							ActiveIPAddress = IPAddress ?? "127.0.0.1";

							return true;
						}
					}

					// wait before trying to again
					Thread.Sleep(200);

					// sent start request again (won't do anything if already started)
					ActivityManagerSendAndWait(Device, PackageName, StartRequestParams);

					GetListenStatus(Device, ServerPort, out bUSB, out bWifi, out WifiAddress);
				}

				if (IsDeviceSleeping(Device))
				{
					Logger.LogWarning("Device screen is off or locked — wake the device and try again.");
				}
				Logger.LogInformation("Did not find a bind listener");
				return false;
			}

			// try 5 times, this is faster than looking response in logcat
			while (tries-- > 0)
			{
				// wait before trying to connect
				Thread.Sleep(250);

				if (OpenConnection(IPAddress ?? "127.0.0.1"))
				{
					// remember if needed to reestablish connection for retries
					ActivePackageName = PackageName;
					ActiveToken = Token;
					ActiveIPAddress = IPAddress ?? "127.0.0.1";

					return true;
				}

				// sent start request again (won't do anything if already started)
				ActivityManagerSendAndWait(Device, PackageName, StartRequestParams);
			}

			if (IsDeviceSleeping(Device))
			{
				Logger.LogWarning("Device screen is off or locked — wake the device and try again.");
			}
			Logger.LogInformation("Timed out on connection attempts");
			return false;
		}

		public void TerminateServer()
		{
			// try to connect if not already connected
			if (ClientSocket == null)
			{
				if (!OpenConnection())
				{
					return;
				}
			}

			if (ClientSocket != null)
			{
				try
				{
					int bytesSent = SocketSend(false, CommandPacket(Command_Terminate, 0));

					// close socket
					ClientSocket.Shutdown(SocketShutdown.Both);
					ClientSocket.Close();
					ClientSocket.Dispose();
					ClientSocket = null;
				}
				catch (SocketException se)
				{
					Logger.LogWarning("SocketException: {Arg0}", se.ToString());
				}
				catch (ObjectDisposedException)
				{
					// allow it
				}
				catch (Exception e)
				{
					Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				}
			}
		}

		public void CloseConnection()
		{
			Stats_Stopwatch = null;
			if (ClientSocket != null)
			{
				if (!ClientSocket.Connected)
				{
					return;
				}

				try
				{
					int bytesSent = SocketSend(false, CommandPacket(Command_Close, 0));

					// close socket
					ClientSocket.Shutdown(SocketShutdown.Both);
					ClientSocket.Close();
					ClientSocket.Dispose();
					ClientSocket = null;
				}
				catch (SocketException se)
				{
					Logger.LogWarning("SocketException: {Arg0}", se.ToString());
				}
				catch (ObjectDisposedException)
				{
					// allow it
				}
				catch (Exception e)
				{
					Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				}
			}

			if (HostPort != -1)
			{
				ForwardPort_Remove(Device, HostPort);
				HostPort = -1;
			}
		}

		public string Query(string Filepath, bool bStripEndingSlash = false)
		{
			string? result = GetStringResult(Command_Query, Filepath);
			if (result != null && bStripEndingSlash && result.EndsWith("/"))
			{
				return result.Substring(0, result.Length - 1);
			}
			return result ?? "";
		}

		public string? GetProp(string Filepath)
		{
			return GetStringResult(Command_GetProp, Filepath);
		}

		/// <summary>
		/// Returns (FreeBytes, TotalBytes) for the volume containing <paramref name="Path"/>.
		/// Returns (-1, -1) on error or when connected to a pre-v103 server.
		/// </summary>
		public (long FreeBytes, long TotalBytes) QueryStorage(string Path)
		{
			if (ActiveVersion < ServerVersion_QueryStorage || ClientSocket == null)
			{
				return (-1, -1);
			}
			try
			{
				byte[] PathMsg = Encoding.UTF8.GetBytes(Path + "\0");
				SocketSend(false, CommandPacket(Command_QueryStorage, PathMsg.Length));
				SocketSend(false, PathMsg);
				long FreeBytes = ResultSize();
				if (FreeBytes < 0)
				{
					return (-1, -1);
				}
				long TotalBytes = ResultSize();
				return (FreeBytes, TotalBytes);
			}
			catch (Exception E)
			{
				Logger.LogWarning("QueryStorage failed: {Message}", E.Message);
				CloseConnection();
				return (-1, -1);
			}
		}

		public bool SetBaseDir(string Filepath)
		{
			if (Filepath.EndsWith("/"))
			{
				Filepath = Filepath.Substring(0, Filepath.Length - 1);
			}
			lock (_baseDirLock)
			{
				LastBaseDir = Filepath;
			}
			return GetBoolResult(Command_SetBaseDir, Filepath);
		}

		public bool DirExists(string Filepath)
		{
			return GetBoolResult(Command_DirExists, Filepath);
		}

		public string? DirList(string Filepath)
		{
			return GetStringResult(Command_DirList, Filepath);
		}

		/// <summary>
		/// DirList with explicit option flags. Options is a string of single-char flags:
		///   R = recurse, S = include filesize, A = include POSIX permissions, T = include mtime_ms (v104+).
		/// On pre-v104 servers the T flag is silently stripped.
		/// </summary>
		public string? DirList(string Filepath, string Options)
		{
			if (string.IsNullOrEmpty(Options))
			{
				return DirList(Filepath);
			}
			string EffectiveOptions = Options;
			if (ActiveVersion < ServerVersion_FileMTime && EffectiveOptions.Contains('T'))
			{
				Logger.LogDebug("DirList: stripping T flag (server version {Ver} < 104)", ActiveVersion);
				EffectiveOptions = EffectiveOptions.Replace("T", "");
				if (EffectiveOptions.Length == 0)
				{
					return DirList(Filepath);
				}
			}
			string Param = EffectiveOptions + ":" + Filepath;
			return GetStringResult(Command_DirList, Param);
		}

		public string? DirListFlat(string Filepath)
		{
			return GetStringResult(Command_DirListFlat, Filepath);
		}

		public string? DirListFlat(string Filepath, string Options)
		{
			if (string.IsNullOrEmpty(Options))
			{
				return DirListFlat(Filepath);
			}
			string EffectiveOptions = Options;
			if (ActiveVersion < ServerVersion_FileMTime && EffectiveOptions.Contains('T'))
			{
				Logger.LogDebug("DirListFlat: stripping T flag (server version {Ver} < 104)", ActiveVersion);
				EffectiveOptions = EffectiveOptions.Replace("T", "");
				if (EffectiveOptions.Length == 0)
				{
					return DirListFlat(Filepath);
				}
			}
			string Param = EffectiveOptions + ":" + Filepath;
			return GetStringResult(Command_DirListFlat, Param);
		}

		public bool DirCreate(string Filepath) => DirCreate(Filepath, out _);
		public bool DirCreate(string Filepath, out string? ErrorMessage)
		{
			(bool ok, string? err) = GetBoolResultWithError(Command_DirCreate, Filepath);
			ErrorMessage = err;
			return ok;
		}

		public bool DirDelete(string Filepath) => DirDelete(Filepath, out _);
		public bool DirDelete(string Filepath, out string? ErrorMessage)
		{
			(bool ok, string? err) = GetBoolResultWithError(Command_DirDelete, Filepath);
			ErrorMessage = err;
			return ok;
		}

		public bool DirDeleteRecurse(string Filepath) => DirDeleteRecurse(Filepath, out _);
		public bool DirDeleteRecurse(string Filepath, out string? ErrorMessage)
		{
			(bool ok, string? err) = GetBoolResultWithError(Command_DirDeleteRecurse, Filepath);
			ErrorMessage = err;
			return ok;
		}

		public bool FileExists(string Filepath)
		{
			return GetBoolResult(Command_FileExists, Filepath);
		}

		public bool FileDelete(string Filepath) => FileDelete(Filepath, out _);
		public bool FileDelete(string Filepath, out string? ErrorMessage)
		{
			(bool ok, string? err) = GetBoolResultWithError(Command_FileDelete, Filepath);
			ErrorMessage = err;
			return ok;
		}

		public bool FileCopy(string SourcePath, string DestPath) => FileCopy(SourcePath, DestPath, out _);
		public bool FileCopy(string SourcePath, string DestPath, out string? ErrorMessage)
		{
			(bool ok, string? err) = GetBoolResultWithError(Command_FileCopy, SourcePath + "\0" + DestPath);
			ErrorMessage = err;
			return ok;
		}

		public bool FileMove(string SourcePath, string DestPath) => FileMove(SourcePath, DestPath, out _);
		public bool FileMove(string SourcePath, string DestPath, out string? ErrorMessage)
		{
			(bool ok, string? err) = GetBoolResultWithError(Command_FileMove, SourcePath + "\0" + DestPath);
			ErrorMessage = err;
			return ok;
		}

		public bool FileRead(string SourcePath, string DestPath)
		{
			Boolean Result = false;

			Logger.LogInformation("FileRead {SourcePath}", SourcePath);

			if (ClientSocket == null)
			{
				return Result;
			}

			if (File.Exists(DestPath))
			{
				File.Delete(DestPath);
			}

			try
			{
				// deal with LastBaseDir substitution
				SourcePath = OptimizePath(SourcePath);

				byte[] paramMessage = Encoding.UTF8.GetBytes(SourcePath + "\0");
				long paramSize = paramMessage.Length;
				byte[] commandMessage = CommandPacket(Command_FileRead, paramSize);

				int bytesSent = SocketSend(false, commandMessage);
				bytesSent = SocketSend(false, paramMessage);

				long resultSize = ResultSize();
				long startSize = resultSize;
				if (resultSize < 0)
				{
					string? fileReadError = (ActiveVersion >= 102) ? GetStringResult() : null;
					var Err = CategorizeServerError("FileRead", fileReadError);
					SetLastError(Err);
					LogCategorizedError(SourcePath, Err);
					return Result;
				}
				long MTimeMs = (ActiveVersion >= ServerVersion_FileMTime) ? ReadInt64() : 0L;
				if (resultSize >= 0)
				{
					int bytesRead;
					byte[] buffer = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);

					Stats_FilesRead++;

					long remaining = resultSize;
					try
					{
						using (FileStream fileStream = File.Open(DestPath, FileMode.Create, FileAccess.Write))
						using (BufferedStream bufferedStream = new BufferedStream(fileStream))
						{
							while (remaining > 0)
							{
								int readSize = remaining > FILE_BUFFERSIZE ? FILE_BUFFERSIZE : (int)remaining;
								bytesRead = SocketReceive(true, buffer, readSize);
								if (bytesRead <= 0)
								{
									break;
								}
								remaining -= bytesRead;
								bufferedStream.Write(buffer, 0, bytesRead);
								Stats_CompressedBytesReceived += bytesRead;
							}
						}
					}
					catch (Exception e)
					{
						Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
						// drain received data to keep protocol in sync
						while (remaining > 0)
						{
							int readSize = remaining > FILE_BUFFERSIZE ? FILE_BUFFERSIZE : (int)remaining;
							bytesRead = SocketReceive(true, buffer, readSize);
							if (bytesRead <= 0)
							{
								break;
							}
							remaining -= bytesRead;
						}
						return Result;
					}
					finally
					{
						ArrayPool<byte>.Shared.Return(buffer);
					}

					if (remaining == 0)
					{
						Result = true;
						ApplyMTime(DestPath, MTimeMs);
					}
					else
					{
						Logger.LogError("FileRead incomplete for {SourcePath}: received {Got}/{Total} bytes",
							SourcePath, startSize - remaining, startSize);
					}
				}
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		private void DrainSocket(long Remaining, byte[] Buf)
		{
			while (Remaining > 0)
			{
				int ReadSize = Remaining > Buf.Length ? Buf.Length : (int)Remaining;
				int BytesRead = SocketReceive(true, Buf, ReadSize);
				if (BytesRead <= 0)
				{
					break;
				}
				Remaining -= BytesRead;
			}
		}

		public bool FileRead(string SourcePath, string DestPath,
			IProgress<TransferProgress>? Progress,
			CancellationToken Ct = default)
		{
			bool Result = false;

			Logger.LogInformation("FileRead {SourcePath}", SourcePath);

			if (ClientSocket == null)
			{
				return Result;
			}

			if (File.Exists(DestPath))
			{
				File.Delete(DestPath);
			}

			try
			{
				SourcePath = OptimizePath(SourcePath);

				byte[] ParamMessage = Encoding.UTF8.GetBytes(SourcePath + "\0");
				long ParamSize = ParamMessage.Length;
				byte[] CommandMessage = CommandPacket(Command_FileRead, ParamSize);

				SocketSend(false, CommandMessage);
				SocketSend(false, ParamMessage);

				long FileSize = ResultSize();
				long StartSize = FileSize;
				if (FileSize < 0)
				{
					string? FileReadError = (ActiveVersion >= 102) ? GetStringResult() : null;
					var Err = CategorizeServerError("FileRead", FileReadError);
					SetLastError(Err);
					LogCategorizedError(SourcePath, Err);
					return Result;
				}
				long MTimeMs = (ActiveVersion >= ServerVersion_FileMTime) ? ReadInt64() : 0L;
				if (FileSize >= 0)
				{
					int BytesRead;
					byte[] Buffer = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);
					string FileName = Path.GetFileName(SourcePath);

					Stats_FilesRead++;

					long Remaining = FileSize;
					long BytesDone = 0;
					Stopwatch Sw = Stopwatch.StartNew();
					try
					{
						using (FileStream FileStream = File.Open(DestPath, FileMode.Create, FileAccess.Write))
						using (BufferedStream BufferedStream = new BufferedStream(FileStream))
						{
							while (Remaining > 0)
							{
								int ReadSize = Remaining > FILE_BUFFERSIZE ? FILE_BUFFERSIZE : (int)Remaining;
								BytesRead = SocketReceive(true, Buffer, ReadSize);
								if (BytesRead <= 0)
								{
									break;
								}
								Remaining -= BytesRead;
								BytesDone += BytesRead;
								BufferedStream.Write(Buffer, 0, BytesRead);
								Stats_CompressedBytesReceived += BytesRead;

								if (Progress != null)
								{
									long Bps = Sw.Elapsed.TotalSeconds > 0.1 ? (long)(BytesDone / Sw.Elapsed.TotalSeconds) : 0;
									Progress.Report(new TransferProgress(FileName, BytesDone, FileSize, Bps, 1, 1));
								}
								if (Ct.IsCancellationRequested)
								{
									DrainSocket(Remaining, Buffer);
									SetCancelled("FileRead");
									return false;
								}
							}
						}
					}
					catch (Exception e)
					{
						Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
						DrainSocket(Remaining, Buffer);
						return Result;
					}
					finally
					{
						ArrayPool<byte>.Shared.Return(Buffer);
					}

					if (Remaining == 0)
					{
						Result = true;
						ApplyMTime(DestPath, MTimeMs);
					}
					else
					{
						Logger.LogError("FileRead incomplete for {SourcePath}: received {Got}/{Total} bytes",
							SourcePath, StartSize - Remaining, StartSize);
					}
				}
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		public bool FileRead(string SourcePath, Stream Dest,
			IProgress<TransferProgress>? Progress,
			CancellationToken Ct = default,
			Action<long>? OnSizeKnown = null,
			bool SuppressError = false,
			Action<long>? OnMTimeKnown = null)
		{
			bool Result = false;

			if (ClientSocket == null)
			{
				return Result;
			}

			try
			{
				SourcePath = OptimizePath(SourcePath);
				string FileName = Path.GetFileName(SourcePath);

				byte[] ParamMsg = Encoding.UTF8.GetBytes(SourcePath + "\0");
				long ParamSize = ParamMsg.Length;
				byte[] CmdMsg = CommandPacket(Command_FileRead, ParamSize);

				SocketSend(false, CmdMsg);
				SocketSend(false, ParamMsg);

				long ResultBytes = ResultSize();
				if (ResultBytes < 0)
				{
					string? FileReadError = (ActiveVersion >= 102) ? GetStringResult() : null;
					var Err = CategorizeServerError("FileRead", FileReadError);
					SetLastError(Err);
					if (!SuppressError)
					{
						LogCategorizedError(SourcePath, Err);
					}
					return Result;
				}

				OnSizeKnown?.Invoke(ResultBytes);
				long StreamMTimeMs = (ActiveVersion >= ServerVersion_FileMTime) ? ReadInt64() : 0L;
				// Stream callers don't have a destination path; OnMTimeKnown lets them stamp the file themselves if applicable.
				OnMTimeKnown?.Invoke(StreamMTimeMs);

				byte[] Buf = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);
				Stats_FilesRead++;

				long Remaining = ResultBytes;
				long BytesDone = 0;
				Stopwatch Sw = Stopwatch.StartNew();

				try
				{
					while (Remaining > 0)
					{
						int ReadSize = Remaining > FILE_BUFFERSIZE ? FILE_BUFFERSIZE : (int)Remaining;
						int BytesRead = SocketReceive(true, Buf, ReadSize);
						if (BytesRead <= 0)
						{
							break;
						}
						Remaining -= BytesRead;
						BytesDone += BytesRead;
						Dest.Write(Buf, 0, BytesRead);
						Stats_CompressedBytesReceived += BytesRead;

						if (Progress != null)
						{
							long Bps = Sw.Elapsed.TotalSeconds > 0.1 ? (long)(BytesDone / Sw.Elapsed.TotalSeconds) : 0;
							Progress.Report(new TransferProgress(FileName, BytesDone, ResultBytes, Bps, 1, 1));
						}
						if (Ct.IsCancellationRequested)
						{
							DrainSocket(Remaining, Buf);
							SetCancelled("FileRead");
							return false;
						}
					}
				}
				catch (Exception e)
				{
					Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
					DrainSocket(Remaining, Buf);
					return Result;
				}
				finally
				{
					ArrayPool<byte>.Shared.Return(Buf);
				}

				if (Remaining == 0)
				{
					Result = true;
				}
				else
				{
					Logger.LogError("FileRead incomplete for {SourcePath}: received {Got}/{Total} bytes",
					    SourcePath, ResultBytes - Remaining, ResultBytes);
				}
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		public string? FileReadString(string SourcePath)
		{
			if (ClientSocket == null)
			{
				return null;
			}

			try
			{
				// deal with LastBaseDir substitution
				SourcePath = OptimizePath(SourcePath);

				{
					byte[] paramMessage = Encoding.UTF8.GetBytes(SourcePath + "\0");
					long paramSize = paramMessage.Length;
					byte[] commandMessage = CommandPacket(Command_FileRead, paramSize);

					SocketSend(false, commandMessage);
					SocketSend(false, paramMessage);
				}

				long resultSize = ResultSize();
				if (resultSize >= 0)
				{
					byte[] buffer = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);

					Stats_FilesRead++;

					try
					{
						using (MemoryStream stringStream = new MemoryStream())
						{
							for (long remaining = resultSize; remaining > 0;)
							{
								int readSize = remaining > FILE_BUFFERSIZE ? FILE_BUFFERSIZE : (int)remaining;
								int bytesRead = SocketReceive(true, buffer, readSize);
								remaining -= bytesRead;
								stringStream.Write(buffer, 0, bytesRead);
								Stats_CompressedBytesReceived += bytesRead;
							}

							stringStream.Position = 0;
							return new StreamReader(stringStream).ReadToEnd();
						}
					}
					catch (Exception e)
					{
						Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
						
						// ignore received data
						for (long remainingSkip = resultSize; remainingSkip > 0;)
						{
							int readSize = remainingSkip > FILE_BUFFERSIZE ? FILE_BUFFERSIZE : (int)remainingSkip;
							int bytesRead = SocketReceive(true, buffer, readSize);
							remainingSkip -= bytesRead;
						}
					}
					finally
					{
						ArrayPool<byte>.Shared.Return(buffer);
					}
				}
				else if (ActiveVersion >= ServerVersion_WiFiStable)
				{
					long ErrSize = ResultSize();
					if (ErrSize > 0)
					{
						byte[] errBuf = new byte[ErrSize];
						SocketReceiveExact(true, errBuf, (int)ErrSize);
						Logger.LogDebug("FileReadString {Path}: {Err}", SourcePath, Encoding.UTF8.GetString(errBuf));
					}
				}
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				
				CloseConnection();
			}
			
			return null;
		}
		
		private const int RetriesMax = 5;
		private const int RetryMillisecondsDelay = 5000;

		public void ResetBaseDir()
		{
			lock (_baseDirLock)
			{
				LastBaseDir = "";
			}
		}

		public bool FileWrite(string SourcePath, string DestPath, int bLog = 0)
		{
			if (ClientSocket == null)
			{
				return false;
			}

			// with no network errors, return the result of filesystem IO process
			// with network error, try reconnect
			// with reconnect error, retry reconnect
			// with reconnect success, try filesystem IO process
			int TryNum = 0;
			bool HasNetError = false;
			while (true)
			{
				if (!HasNetError)
				{
					(bool Result, HasNetError) = FileWriteInternal(SourcePath, DestPath, bLog);
					if (!HasNetError)
					{
						return Result;
					}
				}

				if (TryNum++ == RetriesMax)
				{
					Logger.LogError($"Failed to write {DestPath} after {RetriesMax} retries. Check: device still connected? RemoteFileManager service running on device? Device storage full?");
				Logger.LogInformation($"Too many retries writing {DestPath}; giving up");
					break;
				}

				Logger.LogInformation($"Retry {TryNum}/{RetriesMax} writing file {DestPath} because of network error");
				if (ClientSocket == null || !ClientSocket.Connected)
				{
					try
					{
						ClientSocket?.Close();
						ClientSocket?.Dispose();
					}
					catch (Exception ex)
					{
						Logger.LogWarning("Exception closing socket during retry cleanup: {Message}", ex.Message);
					}
					ClientSocket = null;

					// H4 fix: release the existing ADB forward; OpenConnection() will allocate a
					// fresh one on retry. Without this, every retry leaked a forward entry in adb's
					// table; long-running tools that retry many times could exhaust forwards.
					if (HostPort != -1)
					{
						ForwardPort_Remove(Device, HostPort);
						HostPort = -1;
					}
				}
				Thread.Sleep(RetryMillisecondsDelay);

				bool bUSB;
				bool bWifi;
				string WifiAddress;
				if (GetListenStatus(Device, ServerPort, out bUSB, out bWifi, out WifiAddress))
				{
					bool bIsUSB = (ActiveIPAddress == null || ActiveIPAddress == "" || ActiveIPAddress == "127.0.0.1");
					if ((bUSB && bIsUSB) || (bWifi && !bIsUSB))
					{
						HasNetError = !OpenConnection();
						continue;
					}
					HasNetError = !StartServer(ActivePackageName, ActiveToken, ActiveIPAddress ?? "127.0.0.1");
					continue;
				}
				HasNetError = !OpenConnection();
			}

			return false;
		}

		private (bool Result, bool HasNetworkError) FileWriteInternal_Normal(string SourcePath, string DestPath, int bLog = 0)
		{
			bool Result = false;
			bool HasNetError = false;
			try
			{
				using (FileStream fileStream = new FileStream(SourcePath, FileMode.Open, FileAccess.Read, FileShare.None, 4096, FileOptions.SequentialScan))
				{
					// deal with LastBaseDir substitution
					DestPath = OptimizePath(DestPath);
					if (bLog > 0)
					{
						Logger.LogInformation("{bLog}> Writing {DestPath}", bLog, DestPath);
					}

					long fileSize = fileStream.Length;
					Stats_FilesWrite++;

					int bytesSent;
					int bytesRead;
					long remaining = fileSize;

					byte[] paramMessage = Encoding.UTF8.GetBytes(DestPath + "\0");
					int headerSize = paramMessage.Length;
					long paramSize = headerSize + fileSize;

					if (BatchBuffer != null)
					{
						byte[] commandMessage = CommandPacket(Command_FileWrite, paramSize);
						bytesSent = SocketSend(false, commandMessage);
						bytesSent = SocketSend(false, paramMessage);

						// directly read into batch buffer for minimal copies
						while (remaining > 0)
						{
							int batchRemaining = BATCH_BUFFERSIZE - BatchBufferIndex;
							int chunkSize = (int)(BatchBufferIndex + remaining > BATCH_BUFFERSIZE ? BATCH_BUFFERSIZE - BatchBufferIndex : remaining);
							bytesRead = fileStream.Read(BatchBuffer, BatchBufferIndex, chunkSize);

							// need to do this here since SocketSend not called
							if (RecordStream != null)
							{
								RecordStream.Write(BatchBuffer, BatchBufferIndex, bytesRead);
							}

							Stats_CompressedBytesSent += bytesRead;
							Stats_TotalBytesSent += bytesRead;
							Stats_PayloadBytesSent += bytesRead;

							BatchBufferIndex += bytesRead;
							remaining -= bytesRead;

							if (BatchBufferIndex == BATCH_BUFFERSIZE)
							{
								if (!Batch_Flush())
								{
									HasNetError = true;
									return (false, true);
								}
							}
						}
					}
					else
					{
						// Build combined header: 8-byte command packet + NUL-terminated dest path.
						byte[] commandMessage = new byte[8 + headerSize];
						commandMessage[0] = (byte)(Command_FileWrite & 255);
						commandMessage[1] = (byte)((Command_FileWrite >> 8) & 255);
						commandMessage[2] = (byte)(paramSize & 255);
						commandMessage[3] = (byte)((paramSize >> 8) & 255);
						commandMessage[4] = (byte)((paramSize >> 16) & 255);
						commandMessage[5] = (byte)((paramSize >> 24) & 255);
						commandMessage[6] = (byte)((paramSize >> 32) & 255);
						commandMessage[7] = (byte)((paramSize >> 40) & 255);
						Buffer.BlockCopy(paramMessage, 0, commandMessage, 8, headerSize);

						if (!bBlockSend && RecordStream == null)
						{
							// SendFile path: release our file lock then let the OS kernel stream
							// file→socket (TransmitFile on Windows, sendfile(2) on Linux/macOS).
							fileStream.Dispose();
							ClientSocket!.SendFile(SourcePath, commandMessage, null, TransmitFileOptions.UseDefaultWorkerThread);
							Stats_TotalBytesSent      += commandMessage.Length + fileSize;
							Stats_PayloadBytesSent    += fileSize;
							Stats_CompressedBytesSent += fileSize;
						}
						else
						{
							// Fallback: bBlockSend mode or RecordStream active.
							bytesSent = SocketSend(false, commandMessage);
							byte[] buffer = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);
							try
							{
								while ((bytesRead = fileStream.Read(buffer, 0, FILE_BUFFERSIZE)) != 0)
								{
									bytesSent = SocketSend(true, buffer, bytesRead);
									Stats_CompressedBytesSent += bytesSent;
								}
							}
							finally
							{
								ArrayPool<byte>.Shared.Return(buffer);
							}
						}
					}
				}
				// For server v102+, read the result code the server sends after writing
				if (ActiveVersion >= 102)
				{
					long writeResult = ResultSize();
					if (writeResult < 0)
					{
						// Consume the error string the server appended (avoids socket desync on retry)
						string? ErrorMsg = GetStringResult();
						var Err = CategorizeServerError("FileWrite", ErrorMsg);
						SetLastError(Err);
						LogCategorizedError(DestPath, Err);
						HasNetError = false;
						return (false, false);
					}
				}
				Result = true;
			}
			catch (IOException e)
			{
				SetClientError(ServerErrorCategory.IOError, "FileWrite",
					$"failed to read source file: {e.Message}",
					"check the local source file exists and is readable");
				Logger.LogError("Failed to read source file {SourcePath}: {Message}", SourcePath, e.Message);
			}
			catch (SocketException e)
			{
				HasNetError = true;
				Logger.LogWarning("{bLog}> Network Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
			}
			catch (Exception e)
			{
				Logger.LogError("{bLog}> Unexpected Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
			}
			return (Result, HasNetError);
		}

		private (bool Result, bool HasNetworkError) FileWriteInternal(string SourcePath, string DestPath, int bLog = 0)
		{
			if (BatchBuffer != null || ActiveVersion < ServerVersion_Handshake)
			{
				return FileWriteInternal_Normal(SourcePath, DestPath, bLog);
			}

			bool Result = false;
			bool HasNetError = false;
			byte[]? buffer = null;
			try
			{
				using (FileStream fileStream = new FileStream(SourcePath, FileMode.Open, FileAccess.Read, FileShare.None, 4096, FileOptions.SequentialScan))
				{
					long fileSize = fileStream.Length;
					if (fileSize <= FILE_BUFFERSIZE)
					{
						// Small file: delegate to normal path which handles OptimizePath itself.
						// Do NOT call OptimizePath here — FileWriteInternal_Normal calls it too,
						// and a double-call corrupts LastBaseDir (turns ^dir/file into ^^/file).
						// Explicit Close() (not redundant with `using`): the recursive call below
						// opens the same file with FileShare.None, so we must release the lock
						// before the using block's dispose at return-time.
						fileStream.Close();
						return FileWriteInternal_Normal(SourcePath, DestPath, bLog);
					}

					// Large file only: resolve path for the handshake/resume path.
					DestPath = OptimizePath(DestPath);

					if (bLog > 0)
					{
						Logger.LogInformation("{bLog}> Writing {DestPath}", bLog, DestPath);
					}

					// get timestamp of file to use for validating resume
					long Timestamp = File.GetLastWriteTimeUtc(SourcePath).ToBinary();

					int BytesRead;
					int BytesSent = 0;
					buffer = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);

					// send file size and timestamp
					byte[] paramMessage = Encoding.UTF8.GetBytes(DestPath + "\0");
					int headerSize = paramMessage.Length;
					long paramSize = headerSize + 8 + fileSize;

					// reduce the number of SocketSends
					byte[] commandMessage = new byte[8 + 8 + headerSize];
					commandMessage[0] = (byte)(Command_FileWriteHandshake & 255);
					commandMessage[1] = (byte)((Command_FileWriteHandshake >> 8) & 255);
					commandMessage[2] = (byte)(paramSize & 255);
					commandMessage[3] = (byte)((paramSize >> 8) & 255);
					commandMessage[4] = (byte)((paramSize >> 16) & 255);
					commandMessage[5] = (byte)((paramSize >> 24) & 255);
					commandMessage[6] = (byte)((paramSize >> 32) & 255);
					commandMessage[7] = (byte)((paramSize >> 40) & 255);
					commandMessage[8] = (byte)(Timestamp & 255);
					commandMessage[9] = (byte)((Timestamp >> 8) & 255);
					commandMessage[10] = (byte)((Timestamp >> 16) & 255);
					commandMessage[11] = (byte)((Timestamp >> 24) & 255);
					commandMessage[12] = (byte)((Timestamp >> 32) & 255);
					commandMessage[13] = (byte)((Timestamp >> 40) & 255);
					commandMessage[14] = (byte)((Timestamp >> 48) & 255);
					commandMessage[15] = (byte)((Timestamp >> 56) & 255);
					Buffer.BlockCopy(paramMessage, 0, commandMessage, 16, headerSize);
					int bytesSent = SocketSend(false, commandMessage);

					// wait for return (error, full file, or place to resume transfer)
					long resultSize = ResultSize();
					if (resultSize == -1)
					{
						// error with file
						Result = false;
					}
					else if (resultSize == 0)
					{
						// send full file
						Stats_FilesWrite++;
						while ((BytesRead = fileStream.Read(buffer, 0, FILE_BUFFERSIZE)) != 0)
						{
							BytesSent = SocketSend(true, buffer, BytesRead);
							Stats_CompressedBytesSent += BytesSent;
						}
						// L1 fix: redundant fileStream.Close() removed — `using` disposes at scope exit.
						ClientSocket!.ReceiveTimeout = WriteAckTimeoutMs(fileSize);
						Result = GetStringResult() == "true";
						ClientSocket!.ReceiveTimeout = 30000;
					}
					else
					{
						// may already be the same size
						if (resultSize < fileSize)
						{
							// send from end of file on device (append)
							Stats_FilesWrite++;
							fileStream.Seek(resultSize, SeekOrigin.Begin);
							while ((BytesRead = fileStream.Read(buffer, 0, FILE_BUFFERSIZE)) != 0)
							{
								BytesSent = SocketSend(true, buffer, BytesRead);
								Stats_CompressedBytesSent += BytesSent;
							}
						}
						// L1 fix: redundant fileStream.Close() removed — `using` disposes at scope exit.
						ClientSocket!.ReceiveTimeout = WriteAckTimeoutMs(fileSize);
						Result = GetStringResult() == "true";
						ClientSocket!.ReceiveTimeout = 30000;
					}
				}
			}
			catch (IOException ioe)
			{
				// M2 fix: was silently swallowed with just `// file not found` — caller had no
				// diagnostic. Surface as a categorized client error so LastError is populated.
				SetClientError(ServerErrorCategory.IOError, "FileWriteHandshake",
					$"failed to read source file: {ioe.Message}",
					"check the local source file exists and is readable");
				Logger.LogError("Failed to read source file {SourcePath}: {Message}", SourcePath, ioe.Message);
			}
			catch (SocketException e)
			{
				HasNetError = true;
				Logger.LogWarning("{bLog}> Network Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
			}
			catch (Exception e)
			{
				Logger.LogError("{bLog}> Unexpected Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
			}
			finally
			{
				if (buffer != null)
				{
					ArrayPool<byte>.Shared.Return(buffer);
				}
			}
			return (Result, HasNetError);
		}

		public bool FileWriteCompressed(string SourcePath, string DestPath, char CompType = '\0', int bLog = 0)
		{
			if (ClientSocket == null)
			{
				return false;
			}
			try
			{
				using FileStream Fs = File.Open(SourcePath, FileMode.Open, FileAccess.Read);
				return FileWriteCompressed(Fs, Fs.Length, DestPath, CompType, bLog);
			}
			catch (IOException)
			{
				return false;
			}
			catch (Exception e)
			{
				Logger.LogError("{bLog}> Unexpected Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
				return false;
			}
		}

		public bool FileWriteCompressed(Stream SourceStream, long FileSize, string DestPath, char CompType = '\0', int bLog = 0)
		{
			Boolean Result = false;
			if (ClientSocket == null)
			{
				return Result;
			}
			try
			{
				if (FileSize < 1024)
				{
					return FileWrite(SourceStream, FileSize, DestPath, bLog);
				}

				// deal with LastBaseDir substitution
				DestPath = OptimizePath(DestPath);
				if (bLog > 0)
				{
					Logger.LogInformation("{bLog}> Writing Compressed {DestPath}", bLog, DestPath);
				}

				Stats_FilesWrite++;
				int COMPRESS_BUFFERSIZE = 1024 * 1024;

				int bytesSent;
				int bytesRead;

				char ActualCompType = CompType == '\0' ? BestCompression : CompType;
				byte[] paramMessage = Encoding.UTF8.GetBytes(ActualCompType + DestPath + "\0");
				int headerSize = paramMessage.Length;
				long paramSize = headerSize + FileSize;
				if (BatchBuffer != null)
				{
					byte[] commandMessage = CommandPacket(Command_FileWriteCompressed, paramSize);
					bytesSent = SocketSend(false, commandMessage);
					bytesSent = SocketSend(false, paramMessage);
				}
				else
				{
					// reduce the number of SocketSends if not batching
					byte[] commandMessage = new byte[8 + headerSize];
					commandMessage[0] = (byte)(Command_FileWriteCompressed & 255);
					commandMessage[1] = (byte)((Command_FileWriteCompressed >> 8) & 255);
					commandMessage[2] = (byte)(paramSize & 255);
					commandMessage[3] = (byte)((paramSize >> 8) & 255);
					commandMessage[4] = (byte)((paramSize >> 16) & 255);
					commandMessage[5] = (byte)((paramSize >> 24) & 255);
					commandMessage[6] = (byte)((paramSize >> 32) & 255);
					commandMessage[7] = (byte)((paramSize >> 40) & 255);
					Buffer.BlockCopy(paramMessage, 0, commandMessage, 8, headerSize);
					bytesSent = SocketSend(false, commandMessage);
				}

				// Pool the 1 MB read buffer and per-chunk compressed-packet buffer to avoid
				// per-call heap allocations on the large-file hot path.
				byte[] buffer = System.Buffers.ArrayPool<byte>.Shared.Rent(COMPRESS_BUFFERSIZE + 3);
				byte[] header = new byte[3];
				buffer[0] = 0; buffer[1] = 0; buffer[2] = 0;

				// Compress the first chunk and use the result to decide the strategy for the whole file.
				// Compressible: send compressed result, compress remaining chunks.
				// Incompressible: send raw, skip compression for all remaining chunks.
				bool? fileCompressible = null;

				try
				{
				while (true)
				{
					// Fill buffer before compressing: ensures large chunks so the raw-if-bigger
					// fallback (compsize >= COMPRESS_BUFFERSIZE) fires for incompressible data.
					{ int FillN; bytesRead = 0;
					  while (bytesRead < COMPRESS_BUFFERSIZE && (FillN = SourceStream.Read(buffer, 3 + bytesRead, COMPRESS_BUFFERSIZE - bytesRead)) > 0) { bytesRead += FillN; } }
					if (bytesRead == 0)
					{
						break;
					}
					Stats_CompressedBytesSent += bytesRead;

					byte[] compressedBuf;
					int compsize;
					if (fileCompressible == false)
					{
						// File already determined to be incompressible — skip compression entirely.
						compsize = COMPRESS_BUFFERSIZE; // triggers raw path below
						compressedBuf = Array.Empty<byte>();
					}
					else
					{
						// L4 fix: wrap compressedStream + compressor in `using` so both are
						// disposed deterministically per chunk. We still need GetBuffer() before
						// disposing the MemoryStream, so we capture compressedBuf/compsize first.
						// Write into a MemoryStream; use GetBuffer()+Position to avoid ToArray() copy.
						using MemoryStream compressedStream = new MemoryStream();
						using (Stream compressor = ActualCompType == 'B'
							? new BrotliStream(compressedStream, CompressionLevel.Fastest, leaveOpen: true)
							: (Stream)new GZipStream(compressedStream, CompressionLevel.Fastest, leaveOpen: true))
						{
							compressor.Write(buffer, 3, bytesRead);
						}
						compressedBuf = compressedStream.GetBuffer();
						compsize = (int)compressedStream.Position;
						if (fileCompressible == null)
						{
							// First chunk result determines strategy for the rest of the file.
							fileCompressible = compsize < COMPRESS_BUFFERSIZE;
						}
					}

					if (compsize < COMPRESS_BUFFERSIZE)
					{
						if (BatchBuffer != null)
						{
							// batching will do a block copy so better to do two calls
							header[0] = (byte)(compsize & 255);
							header[1] = (byte)((compsize >> 8) & 255);
							header[2] = (byte)((compsize >> 16) & 255);
							bytesSent = SocketSend(true, header);
							bytesSent = SocketSend(true, compressedBuf, compsize);
						}
						else
						{
							// Pool the per-chunk header+data packet; return immediately after send.
							byte[] compPacket = System.Buffers.ArrayPool<byte>.Shared.Rent(compsize + 3);
							try
							{
								compPacket[0] = (byte)(compsize & 255);
								compPacket[1] = (byte)((compsize >> 8) & 255);
								compPacket[2] = (byte)((compsize >> 16) & 255);
								Buffer.BlockCopy(compressedBuf, 0, compPacket, 3, compsize);
								bytesSent = SocketSend(true, compPacket, compsize + 3);
							}
							finally
							{
								System.Buffers.ArrayPool<byte>.Shared.Return(compPacket);
							}
						}
					}
					else
					{
						// ArrayPool.Rent may return a buffer LARGER than requested (typically the next
						// power-of-two bucket — e.g. 2 MB for a 1 MB+3 request). Sending buffer.Length
						// would leak ~1 MB of uninitialized pool memory onto the wire and desync the
						// server's chunk parser. Always send exactly the protocol-defined chunk size.
						bytesSent = SocketSend(true, buffer, COMPRESS_BUFFERSIZE + 3);
					}
				}
				}
				finally
				{
					System.Buffers.ArrayPool<byte>.Shared.Return(buffer);
				}

				if (ActiveVersion >= 102)
				{
					ClientSocket!.ReceiveTimeout = WriteAckTimeoutMs(FileSize);
					int resultSize = (int)ResultSize();
					ClientSocket!.ReceiveTimeout = 30000;
					if (resultSize > 0)
					{
						byte[] message = new byte[resultSize < FILE_BUFFERSIZE ? resultSize : FILE_BUFFERSIZE];
						int bytesRecv = SocketReceive(false, message, resultSize < FILE_BUFFERSIZE ? resultSize : FILE_BUFFERSIZE);
						string Outcome = Encoding.UTF8.GetString(message, 0, bytesRecv);
						Result = Outcome.StartsWith("true");
						if (!Result)
						{
							bool bStorageFull = Outcome.Contains("No space left") || Outcome.Contains("ENOSPC") || Outcome.Contains("no space");
							if (bStorageFull)
							{
								Logger.LogError("Device storage is full — free up space on the device and retry.");
							}
						}
					}
				}
				else
				{
					Result = true;
				}
			}
			catch (IOException ioe)
			{
				// M2 fix: was silently `Result = false`. Surface so callers can see the cause.
				SetClientError(ServerErrorCategory.IOError, "FileWriteCompressed",
					$"failed to read source file: {ioe.Message}",
					"check the local source file exists and is readable");
				Logger.LogError("Failed to read source file: {Message}", ioe.Message);
				Result = false;
			}
			catch (Exception e)
			{
				Logger.LogError("{bLog}> Unexpected Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
			}
			return Result;
		}

		public bool FileWrite(string SourcePath, string DestPath,
			IProgress<TransferProgress>? Progress,
			CancellationToken Ct = default,
			int bLog = 0)
		{
			if (ClientSocket == null)
			{
				return false;
			}

			bool Result = false;
			try
			{
				using FileStream FileIn = new FileStream(SourcePath, FileMode.Open, FileAccess.Read, FileShare.None, 4096, FileOptions.SequentialScan);
				string DestOpt = OptimizePath(DestPath);
				string FileName = Path.GetFileName(DestPath);
				long FileSize = FileIn.Length;
				Stats_FilesWrite++;

				if (bLog > 0)
				{
					Logger.LogInformation("{bLog}> Writing {DestPath}", bLog, DestOpt);
				}

				byte[] ParamMsg = Encoding.UTF8.GetBytes(DestOpt + "\0");
				int HeaderSize = ParamMsg.Length;
				long ParamSize = HeaderSize + FileSize;

				byte[] CmdMsg = new byte[8 + HeaderSize];
				CmdMsg[0] = (byte)(Command_FileWrite & 255);
				CmdMsg[1] = (byte)((Command_FileWrite >> 8) & 255);
				CmdMsg[2] = (byte)(ParamSize & 255);
				CmdMsg[3] = (byte)((ParamSize >> 8) & 255);
				CmdMsg[4] = (byte)((ParamSize >> 16) & 255);
				CmdMsg[5] = (byte)((ParamSize >> 24) & 255);
				CmdMsg[6] = (byte)((ParamSize >> 32) & 255);
				CmdMsg[7] = (byte)((ParamSize >> 40) & 255);
				System.Buffer.BlockCopy(ParamMsg, 0, CmdMsg, 8, HeaderSize);
				SocketSend(false, CmdMsg);

				byte[] Buf = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);
				long BytesDone = 0;
				int BytesRead;
				Stopwatch Sw = Stopwatch.StartNew();

				try
				{
					while ((BytesRead = FileIn.Read(Buf, 0, FILE_BUFFERSIZE)) != 0)
					{
						if (Ct.IsCancellationRequested)
						{
							SetCancelled("FileWriteCompressed");
							CloseConnection();
							return false;
						}
						int Sent = SocketSend(true, Buf, BytesRead);
						Stats_CompressedBytesSent += Sent;
						BytesDone += BytesRead;
						if (Progress != null)
						{
							long Bps = Sw.Elapsed.TotalSeconds > 0.1 ? (long)(BytesDone / Sw.Elapsed.TotalSeconds) : 0;
							Progress.Report(new TransferProgress(FileName, BytesDone, FileSize, Bps, 1, 1));
						}
					}
				}
				finally
				{
					ArrayPool<byte>.Shared.Return(Buf);
				}
				// L1 fix: redundant FileIn.Close() removed — `using` disposes at scope exit.

				if (ActiveVersion >= 102)
				{
					ClientSocket.ReceiveTimeout = WriteAckTimeoutMs(FileSize);
					long WriteResult = ResultSize();
					ClientSocket.ReceiveTimeout = 30000;
					if (WriteResult < 0)
					{
						string? ErrorMsg = GetStringResult();
						var Err = CategorizeServerError("FileWriteCompressed", ErrorMsg);
						SetLastError(Err);
						LogCategorizedError(DestOpt, Err);
						return false;
					}
				}
				Result = true;
			}
			catch (IOException e)
			{
				SetClientError(ServerErrorCategory.IOError, "FileWriteCompressed",
					$"failed to read source file: {e.Message}",
					"check the local source file exists and is readable");
				Logger.LogError("Failed to read source file {SourcePath}: {Message}", SourcePath, e.Message);
			}
			catch (SocketException e)
			{
				Logger.LogWarning("{bLog}> Network Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
			}
			catch (Exception e)
			{
				Logger.LogError("{bLog}> Unexpected Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
			}
			return Result;
		}

		// Stream overload: write directly from an in-memory/network stream without a temp file.
		// FileSize must be known upfront (use req.ContentLength64 for HTTP uploads).
		public bool FileWrite(Stream SourceStream, long FileSize, string DestPath, int bLog = 0)
		{
			if (ClientSocket == null)
			{
				return false;
			}
			bool Result = false;
			try
			{
				string DestOpt = OptimizePath(DestPath);
				Stats_FilesWrite++;
				if (bLog > 0)
				{
					Logger.LogInformation("{bLog}> Writing {DestPath}", bLog, DestOpt);
				}
				byte[] ParamMsg = Encoding.UTF8.GetBytes(DestOpt + "\0");
				int HeaderSize = ParamMsg.Length;
				long ParamSize = HeaderSize + FileSize;
				byte[] CmdMsg = new byte[8 + HeaderSize];
				CmdMsg[0] = (byte)(Command_FileWrite & 255);
				CmdMsg[1] = (byte)((Command_FileWrite >> 8) & 255);
				CmdMsg[2] = (byte)(ParamSize & 255);
				CmdMsg[3] = (byte)((ParamSize >> 8) & 255);
				CmdMsg[4] = (byte)((ParamSize >> 16) & 255);
				CmdMsg[5] = (byte)((ParamSize >> 24) & 255);
				CmdMsg[6] = (byte)((ParamSize >> 32) & 255);
				CmdMsg[7] = (byte)((ParamSize >> 40) & 255);
				Buffer.BlockCopy(ParamMsg, 0, CmdMsg, 8, HeaderSize);
				SocketSend(false, CmdMsg);
				byte[] Buf = ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);
				try
				{
					int BytesRead;
					while ((BytesRead = SourceStream.Read(Buf, 0, FILE_BUFFERSIZE)) != 0)
					{
						int Sent = SocketSend(true, Buf, BytesRead);
						Stats_CompressedBytesSent += Sent;
					}
				}
				finally
				{
					ArrayPool<byte>.Shared.Return(Buf);
				}
				if (ActiveVersion >= 102)
				{
					ClientSocket.ReceiveTimeout = WriteAckTimeoutMs(FileSize);
					long WriteResult = ResultSize();
					ClientSocket.ReceiveTimeout = 30000;
					if (WriteResult < 0)
					{
						string? ErrorMsg = GetStringResult();
						var Err = CategorizeServerError("FileWriteCompressed", ErrorMsg);
						SetLastError(Err);
						LogCategorizedError(DestOpt, Err);
						return false;
					}
				}
				Result = true;
			}
			catch (SocketException E)
			{
				Logger.LogWarning("{bLog}> Network Exception: {Arg1}", bLog, E.ToString());
				CloseConnection();
			}
			catch (Exception E)
			{
				Logger.LogError("{bLog}> Unexpected Exception: {Arg1}", bLog, E.ToString());
				CloseConnection();
			}
			return Result;
		}

		public bool FileWriteCompressed(string SourcePath, string DestPath,
			IProgress<TransferProgress>? Progress,
			CancellationToken Ct = default,
			char CompType = '\0',
			int bLog = 0)
		{
			if (ClientSocket == null)
			{
				return false;
			}

			// v105+: route through the resume-capable handshake path for large GZIP/Brotli pushes.
			// Oodle ('O') stays on the legacy cmd 26 path because its native Android codepath uses
			// different file-handle semantics that don't compose with the resume sidecar pattern.
			char ResumeRouteType = CompType == '\0' ? BestCompression : CompType;
			if (ActiveVersion >= ServerVersion_CompressedHandshake
				&& (ResumeRouteType == 'Z' || ResumeRouteType == 'B'))
			{
				long PreCheckSize = 0;
				try
				{
					PreCheckSize = new FileInfo(SourcePath).Length;
				}
				catch (Exception PreCheckEx)
				{
					// M3 fix: narrow from bare `catch {}` and add debug breadcrumb. If FileInfo
					// fails (file gone, permission), PreCheckSize stays 0 and we fall through to
					// the legacy path — same behavior, but failures aren't completely silent.
					Logger.LogDebug("PreCheckSize {Path} failed: {Msg}", SourcePath, PreCheckEx.Message);
				}
				if (PreCheckSize > FILE_BUFFERSIZE)
				{
					return FileWriteCompressedHandshake_Internal(SourcePath, DestPath, ResumeRouteType, Progress, Ct, bLog);
				}
			}

			try
			{
				using FileStream FileIn = File.Open(SourcePath, FileMode.Open, FileAccess.Read);
				long FileSize = FileIn.Length;
				if (FileSize < 1024)
				{
					// Explicit Close() (not redundant with `using`): the recursive FileWrite below
					// reopens the same source file, so release the handle here rather than at the
					// using's dispose-on-return.
					FileIn.Close();
					return FileWrite(SourcePath, DestPath, Progress, Ct, bLog);
				}

				string DestOpt = OptimizePath(DestPath);
				string FileName = Path.GetFileName(DestPath);
				if (bLog > 0)
				{
					Logger.LogInformation("{bLog}> Writing Compressed {DestPath}", bLog, DestOpt);
				}

				Stats_FilesWrite++;
				int COMPRESS_BUFFERSIZE = 1024 * 1024;

				char ActualCompType = CompType == '\0' ? BestCompression : CompType;
				byte[] ParamMsg = Encoding.UTF8.GetBytes(ActualCompType + DestOpt + "\0");
				int HeaderSize = ParamMsg.Length;
				long ParamSize = HeaderSize + FileSize;

				byte[] CmdMsg = new byte[8 + HeaderSize];
				CmdMsg[0] = (byte)(Command_FileWriteCompressed & 255);
				CmdMsg[1] = (byte)((Command_FileWriteCompressed >> 8) & 255);
				CmdMsg[2] = (byte)(ParamSize & 255);
				CmdMsg[3] = (byte)((ParamSize >> 8) & 255);
				CmdMsg[4] = (byte)((ParamSize >> 16) & 255);
				CmdMsg[5] = (byte)((ParamSize >> 24) & 255);
				CmdMsg[6] = (byte)((ParamSize >> 32) & 255);
				CmdMsg[7] = (byte)((ParamSize >> 40) & 255);
				System.Buffer.BlockCopy(ParamMsg, 0, CmdMsg, 8, HeaderSize);
				SocketSend(false, CmdMsg);

				byte[] Buf = new byte[COMPRESS_BUFFERSIZE + 3];
				Buf[0] = 0; Buf[1] = 0; Buf[2] = 0;

				int BytesRead;
				long BytesDone = 0;
				Stopwatch Sw = Stopwatch.StartNew();

				// Compress the first chunk and use the result to decide the strategy for the whole file.
				// Compressible: send compressed result, compress remaining chunks.
				// Incompressible: send raw, skip compression for all remaining chunks.
				bool? FileCompressible = null;

				while (true)
				{
					// Fill buffer before compressing (same reason as sync overload).
					{ int FillN; BytesRead = 0;
					  while (BytesRead < COMPRESS_BUFFERSIZE && (FillN = FileIn.Read(Buf, 3 + BytesRead, COMPRESS_BUFFERSIZE - BytesRead)) > 0) { BytesRead += FillN; } }
					if (BytesRead == 0)
					{
						break;
					}
					if (Ct.IsCancellationRequested)
					{
						SetCancelled("FileWriteCompressed");
						CloseConnection();
						return false;
					}

					Stats_CompressedBytesSent += BytesRead;
					BytesDone += BytesRead;

					byte[] CompArray;
					int CompSize;
					if (FileCompressible == false)
					{
						// File already determined to be incompressible — skip compression entirely.
						CompSize = COMPRESS_BUFFERSIZE; // triggers raw path below
						CompArray = Array.Empty<byte>();
					}
					else
					{
						// L4 fix: wrap CompStream + Compressor in `using` for deterministic
						// disposal per chunk. CompStream owns Compressor (no leaveOpen), so the
						// outer using disposes both; ToArray() returns a fresh copy so the
						// returned bytes survive disposal.
						using MemoryStream CompStream = new MemoryStream();
						using (Stream Compressor = ActualCompType == 'B'
							? new BrotliStream(CompStream, CompressionLevel.Fastest)
							: (Stream)new GZipStream(CompStream, CompressionLevel.Fastest))
						{
							Compressor.Write(Buf, 3, BytesRead);
						}
						CompArray = CompStream.ToArray();
						CompSize = CompArray.Length;
						if (FileCompressible == null)
						{
							// First chunk result determines strategy for the rest of the file.
							FileCompressible = CompSize < COMPRESS_BUFFERSIZE;
						}
					}

					if (CompSize < COMPRESS_BUFFERSIZE)
					{
						byte[] CompPacket = new byte[CompSize + 3];
						CompPacket[0] = (byte)(CompSize & 255);
						CompPacket[1] = (byte)((CompSize >> 8) & 255);
						CompPacket[2] = (byte)((CompSize >> 16) & 255);
						System.Buffer.BlockCopy(CompArray, 0, CompPacket, 3, CompSize);
						SocketSend(true, CompPacket);
					}
					else
					{
						SocketSend(true, Buf);
					}

					if (Progress != null)
					{
						long Bps = Sw.Elapsed.TotalSeconds > 0.1 ? (long)(BytesDone / Sw.Elapsed.TotalSeconds) : 0;
						Progress.Report(new TransferProgress(FileName, BytesDone, FileSize, Bps, 1, 1));
					}
				}
				// L1 fix: redundant FileIn.Close() removed — `using` disposes at scope exit.
				return true;
			}
			catch (IOException ioe)
			{
				// M2 fix: was silently `return false`. Surface as a categorized client error.
				SetClientError(ServerErrorCategory.IOError, "FileWriteCompressed",
					$"failed to read source file: {ioe.Message}",
					"check the local source file exists and is readable");
				Logger.LogError("Failed to read source file {SourcePath}: {Message}", SourcePath, ioe.Message);
				return false;
			}
			catch (Exception e)
			{
				Logger.LogError("{bLog}> Unexpected Exception: {Arg1}", bLog, e.ToString());
				CloseConnection();
				return false;
			}
		}

		// v105+: resume-capable compressed write. Routed from FileWriteCompressed when:
		//   - Server is v105+
		//   - Compression type is 'Z' (GZIP) or 'B' (Brotli) — NOT 'O' (Oodle)
		//   - File size > FILE_BUFFERSIZE (resume only matters for large transfers)
		// Wire shape: [cmd=32][paramSize][timestamp:8][compType:1][path][\0][chunks...]
		// Server replies with the resume offset BEFORE chunks; client seeks source and sends from there.
		private bool FileWriteCompressedHandshake_Internal(
			string SourcePath, string DestPath, char ActualCompType,
			IProgress<TransferProgress>? Progress, CancellationToken Ct, int bLog)
		{
			if (ClientSocket == null)
			{
				return false;
			}

			try
			{
				using FileStream FileIn = File.Open(SourcePath, FileMode.Open, FileAccess.Read);
				long FileSize = FileIn.Length;
				string DestOpt = OptimizePath(DestPath);
				string FileName = Path.GetFileName(DestPath);

				long Timestamp = File.GetLastWriteTimeUtc(SourcePath).ToBinary();

				// Build command packet: [cmd:2][paramSize:6][timestamp:8][compType:1][path][\0]
				byte[] PathBytes = Encoding.UTF8.GetBytes(DestOpt + "\0");
				int HeaderSize = 8 + 1 + PathBytes.Length;
				long ParamSize = HeaderSize + FileSize;

				byte[] CmdMsg = new byte[8 + HeaderSize];
				CmdMsg[0] = (byte)(Command_FileWriteCompressedHandshake & 0xFF);
				CmdMsg[1] = (byte)((Command_FileWriteCompressedHandshake >> 8) & 0xFF);
				for (int I = 0; I < 6; I++)
				{
					CmdMsg[2 + I] = (byte)((ParamSize >> (I * 8)) & 0xFF);
				}
				for (int I = 0; I < 8; I++)
				{
					CmdMsg[8 + I] = (byte)((Timestamp >> (I * 8)) & 0xFF);
				}
				CmdMsg[8 + 8] = (byte)ActualCompType;
				System.Buffer.BlockCopy(PathBytes, 0, CmdMsg, 8 + 8 + 1, PathBytes.Length);
				SocketSend(false, CmdMsg);

				// Read resume offset from server (8-byte int64; -1 = error)
				long ResumeOffset = ResultSize();
				if (ResumeOffset < 0)
				{
					string? Err = (ActiveVersion >= 102) ? GetStringResult() : null;
					var SE = CategorizeServerError("FileWriteCompressedHandshake", Err);
					SetLastError(SE);
					LogCategorizedError(DestOpt, SE);
					return false;
				}
				if (ResumeOffset >= FileSize)
				{
					// Server already has the complete file; await final "true" / drain
					ClientSocket!.ReceiveTimeout = WriteAckTimeoutMs(FileSize);
					string? Done = GetStringResult();
					ClientSocket!.ReceiveTimeout = 30000;
					return Done == "true";
				}
				if (ResumeOffset > 0)
				{
					FileIn.Seek(ResumeOffset, SeekOrigin.Begin);
					if (bLog > 0)
					{
						Logger.LogInformation("{bLog}> Resuming Compressed {DestPath} at offset {Offset} of {Total}", bLog, DestOpt, ResumeOffset, FileSize);
					}
				}
				else if (bLog > 0)
				{
					Logger.LogInformation("{bLog}> Writing Compressed {DestPath} (resume-capable)", bLog, DestOpt);
				}

				Stats_FilesWrite++;
				int COMPRESS_BUFFERSIZE = 1024 * 1024;
				byte[] Buf = new byte[COMPRESS_BUFFERSIZE + 3];
				Buf[0] = 0; Buf[1] = 0; Buf[2] = 0;

				int BytesRead;
				long BytesDone = ResumeOffset;
				Stopwatch Sw = Stopwatch.StartNew();
				bool? FileCompressible = null;

				while (true)
				{
					{
						int FillN;
						BytesRead = 0;
						while (BytesRead < COMPRESS_BUFFERSIZE
							&& (FillN = FileIn.Read(Buf, 3 + BytesRead, COMPRESS_BUFFERSIZE - BytesRead)) > 0)
						{
							BytesRead += FillN;
						}
					}
					if (BytesRead == 0)
					{
						break;
					}
					if (Ct.IsCancellationRequested)
					{
						SetCancelled("FileWriteCompressedHandshake");
						CloseConnection();
						return false;
					}

					int SendSize;
					bool SendRaw = false;

					if (FileCompressible == false)
					{
						// Already determined incompressible; send raw
						SendRaw = true;
					}
					else
					{
						// Compress chunk
						byte[] CompressedOut = new byte[BytesRead + 1024];
						int CompressedLen = 0;
						using (var Ms = new MemoryStream(CompressedOut))
						{
							using Stream Compressor = (ActualCompType == 'B')
								? (Stream)new BrotliStream(Ms, CompressionLevel.Fastest, true)
								: (Stream)new GZipStream(Ms, CompressionLevel.Fastest, true);
							Compressor.Write(Buf, 3, BytesRead);
							Compressor.Close();
							CompressedLen = (int)Ms.Position;
						}

						if (FileCompressible == null)
						{
							FileCompressible = (CompressedLen < BytesRead * 95 / 100);
						}

						if (FileCompressible == true && CompressedLen < BytesRead)
						{
							SendSize = CompressedLen;
							byte[] Hdr = new byte[3 + CompressedLen];
							Hdr[0] = (byte)(CompressedLen & 0xFF);
							Hdr[1] = (byte)((CompressedLen >> 8) & 0xFF);
							Hdr[2] = (byte)((CompressedLen >> 16) & 0xFF);
							System.Buffer.BlockCopy(CompressedOut, 0, Hdr, 3, CompressedLen);
							SocketSend(true, Hdr);
							Stats_CompressedBytesSent += SendSize;
						}
						else
						{
							SendRaw = true;
						}
					}

					if (SendRaw)
					{
						// Raw 1 MB chunk: [0,0,0][BytesRead bytes]
						// Only valid if BytesRead == FILE_BUFFERSIZE (server expects 1 MB raw)
						if (BytesRead == COMPRESS_BUFFERSIZE)
						{
							Buf[0] = 0; Buf[1] = 0; Buf[2] = 0;
							SocketSend(true, Buf, 3 + BytesRead);
						}
						else
						{
							// Final partial chunk — still send compressed (server can't handle non-1MB raw)
							byte[] CompressedOut = new byte[BytesRead + 1024];
							int CompressedLen = 0;
							using (var Ms = new MemoryStream(CompressedOut))
							{
								using Stream Compressor = (ActualCompType == 'B')
									? (Stream)new BrotliStream(Ms, CompressionLevel.Fastest, true)
									: (Stream)new GZipStream(Ms, CompressionLevel.Fastest, true);
								Compressor.Write(Buf, 3, BytesRead);
								Compressor.Close();
								CompressedLen = (int)Ms.Position;
							}
							byte[] Hdr = new byte[3 + CompressedLen];
							Hdr[0] = (byte)(CompressedLen & 0xFF);
							Hdr[1] = (byte)((CompressedLen >> 8) & 0xFF);
							Hdr[2] = (byte)((CompressedLen >> 16) & 0xFF);
							System.Buffer.BlockCopy(CompressedOut, 0, Hdr, 3, CompressedLen);
							SocketSend(true, Hdr);
							Stats_CompressedBytesSent += CompressedLen;
						}
					}

					BytesDone += BytesRead;
					if (Progress != null && Sw.Elapsed.TotalSeconds > 0.1)
					{
						long Bps = (long)(BytesDone / Sw.Elapsed.TotalSeconds);
						Progress.Report(new TransferProgress(FileName, BytesDone, FileSize, Bps, 1, 1));
					}
				}

				// Wait for final result string
				ClientSocket!.ReceiveTimeout = WriteAckTimeoutMs(FileSize);
				string? Final = GetStringResult();
				ClientSocket!.ReceiveTimeout = 30000;

				if (Final == "true")
				{
					return true;
				}
				var ServerErr = CategorizeServerError("FileWriteCompressedHandshake", Final);
				SetLastError(ServerErr);
				LogCategorizedError(DestOpt, ServerErr);
				return false;
			}
			catch (Exception E)
			{
				SetClientError(ServerErrorCategory.ConnectionLost, "FileWriteCompressedHandshake",
					$"transfer interrupted: {E.Message}",
					"check connection; rerun the push — the inprogress data on the device will let it resume");
				Logger.LogWarning("FileWriteCompressedHandshake {Path}: {Msg}", DestPath, E.Message);
				CloseConnection();
				return false;
			}
		}

		public bool FileReadCompressed(string SourcePath, string DestPath)
		{
			if (ActiveVersion < ServerVersion_FileReadCompressed)
			{
				return FileRead(SourcePath, DestPath);
			}
			return FileReadCompressed(SourcePath, DestPath, null, default);
		}

		public bool FileReadCompressed(string SourcePath, string DestPath,
			IProgress<TransferProgress>? Progress,
			CancellationToken Ct = default)
		{
			if (ActiveVersion < ServerVersion_FileReadCompressed)
			{
				return FileRead(SourcePath, DestPath, Progress, Ct);
			}
			bool Result = false;

			if (ClientSocket == null)
			{
				return Result;
			}

			if (File.Exists(DestPath))
			{
				File.Delete(DestPath);
			}

			try
			{
				SourcePath = OptimizePath(SourcePath);
				string FileName = Path.GetFileName(SourcePath);

				// Params: preferred compression type + path + NUL
				char PrefType = BestCompression;
				byte[] ParamMsg = Encoding.UTF8.GetBytes(PrefType + SourcePath + "\0");
				long ParamSize = ParamMsg.Length;
				byte[] CmdMsg = CommandPacket(Command_FileReadCompressed, ParamSize);
				SocketSend(false, CmdMsg);
				SocketSend(false, ParamMsg);

				// Server sends: 1-byte actual type, then 8-byte decompressed file size
				byte[] TypeBuf = new byte[1];
				if (SocketReceiveExact(false, TypeBuf, 1) != 1)
				{
					return Result;
				}
				char ActualType = (char)TypeBuf[0];

				long FileSize = ResultSize();
				if (FileSize < 0)
				{
					return Result;
				}
				long MTimeMs = (ActiveVersion >= ServerVersion_FileMTime) ? ReadInt64() : 0L;
				Stats_FilesRead++;
				long BytesDone = 0;
				Stopwatch Sw = Stopwatch.StartNew();
				long Remaining = FileSize;
				byte[] HdrBuf = new byte[3];
				byte[] CompBuf = new byte[FILE_BUFFERSIZE + 1024];
				byte[] DecompBuf = new byte[FILE_BUFFERSIZE + 4096];

				using FileStream FileStream = File.Open(DestPath, FileMode.Create, FileAccess.Write);
				using BufferedStream Buffered = new BufferedStream(FileStream);

				while (Remaining > 0)
				{
					if (Ct.IsCancellationRequested)
					{
						SetCancelled("FileReadCompressed");
						CloseConnection();
						return false;
					}

					if (SocketReceiveExact(true, HdrBuf, 3) != 3)
					{
						break;
					}
					int ChunkSz = HdrBuf[0] | (HdrBuf[1] << 8) | (HdrBuf[2] << 16);
					bool bRaw = (ChunkSz == 0);
					if (bRaw)
					{
						ChunkSz = FILE_BUFFERSIZE;
					}

					if (SocketReceiveExact(true, CompBuf, ChunkSz) != ChunkSz)
					{
						break;
					}

					if (bRaw)
					{
						Buffered.Write(CompBuf, 0, ChunkSz);
						BytesDone += ChunkSz;
						Remaining -= ChunkSz;
					}
					else
					{
						using var DecompIn = new MemoryStream(CompBuf, 0, ChunkSz);
						using Stream DecompStream = ActualType == 'B'
							? (Stream)new BrotliStream(DecompIn, CompressionMode.Decompress)
							: new GZipStream(DecompIn, CompressionMode.Decompress);
						int TotalDecomp = 0;
						int N;
						while ((N = DecompStream.Read(DecompBuf, TotalDecomp, DecompBuf.Length - TotalDecomp)) > 0)
						{
							TotalDecomp += N;
						}
						Buffered.Write(DecompBuf, 0, TotalDecomp);
						BytesDone += TotalDecomp;
						Remaining -= TotalDecomp;
					}

					if (Progress != null)
					{
						long Bps = Sw.Elapsed.TotalSeconds > 0.1 ? (long)(BytesDone / Sw.Elapsed.TotalSeconds) : 0;
						Progress.Report(new TransferProgress(FileName, BytesDone, FileSize, Bps, 1, 1));
					}
				}
				// L1 fix: redundant Buffered.Close() / FileStream.Close() removed —
				// `using` disposes both at scope exit.

				Result = (Remaining == 0);
				if (Result)
				{
					ApplyMTime(DestPath, MTimeMs);
				}
				if (!Result)
				{
					Logger.LogError("FileReadCompressed incomplete for {SourcePath}: received {Got}/{Total} decompressed bytes",
						SourcePath, FileSize - Remaining, FileSize);
				}
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		/// <summary>
		/// Sets the modification time on a device file. Returns false on pre-v104 servers (no-op,
		/// no socket traffic). Wire format: [cmd][paramSize:i48][mtime_ms:i64 LE][path:utf8][\0].
		/// Note: dispatcher reads the 8 mtime bytes BEFORE the path string (mirroring FileWriteHandshake).
		/// </summary>
		public bool SetMTime(string Path, long MTimeMs)
		{
			if (ActiveVersion < ServerVersion_FileMTime || ClientSocket == null)
			{
				return false;
			}
			try
			{
				string OptPath = OptimizePath(Path);
				byte[] PathBytes = Encoding.UTF8.GetBytes(OptPath + "\0");
				long ParamSize = 8 + PathBytes.Length;

				byte[] CmdMsg = CommandPacket(Command_SetMTime, ParamSize);
				byte[] MTimeBytes = new byte[8];
				for (int I = 0; I < 8; I++)
				{
					MTimeBytes[I] = (byte)((MTimeMs >> (I * 8)) & 0xFF);
				}

				SocketSend(false, CmdMsg);
				SocketSend(false, MTimeBytes);
				SocketSend(false, PathBytes);

				long Result = ResultSize();
				if (Result < 0)
				{
					string? RawErr = (ActiveVersion >= 102) ? GetStringResult() : null;
					var Err = CategorizeServerError("SetMTime", RawErr);
					SetLastError(Err);
					// SetMTime failures are non-fatal — log at Warning for visibility but don't escalate.
					Logger.LogWarning("SetMTime {Path} failed [{Cat}]: {Msg}. Suggestion: {Sug}",
						Path, Err.Category, Err.Message, Err.Suggestion);
					return false;
				}
				return true;
			}
			catch (Exception E)
			{
				Logger.LogError("SetMTime {Path} unexpected exception: {Msg}", Path, E.Message);
				CloseConnection();
				return false;
			}
		}

		public bool FileWriteString(string Contents, string DestPath)
		{
			Boolean Result = false;

			if (ClientSocket == null)
			{
				return Result;
			}

			try
			{
				// deal with LastBaseDir substitution
				DestPath = OptimizePath(DestPath);

				byte[] paramMessage = Encoding.UTF8.GetBytes(DestPath + "\0");
				byte[] contentsMessage = Encoding.UTF8.GetBytes(Contents);
				long paramSize = paramMessage.Length + contentsMessage.Length;
				byte[] commandMessage = CommandPacket(Command_FileWrite, paramSize);

				Stats_FilesWrite++;

				int bytesSent = SocketSend(false, commandMessage);
				bytesSent = SocketSend(false, paramMessage);

				Stats_CompressedBytesSent += bytesSent;

				bytesSent = SocketSend(true, contentsMessage);

				/*				int resultSize = (int)ResultSize();
								if (resultSize > 0)
								{
									byte[] message = new byte[resultSize];
									int bytesRecv = SocketReceive(false, message);

									string Outcome = Encoding.UTF8.GetString(message, 0, bytesRecv);
									Result = Outcome == "true";
								}*/
				Result = true;
			}
			catch (Exception e)
			{
				Logger.LogError("Unexpected Exception: {Arg0}", e.ToString());
				CloseConnection();
			}
			return Result;
		}

		public bool PushFile(string InSource, string InDest, bool bCompress = false, int bLog = 0, bool PreserveMTime = false)
		{
			InSource = InSource.Replace("\\", "/");
			InDest = InDest.Replace("\\", "/");

			long SourceBytes = 0;
			try
			{
				SourceBytes = new FileInfo(InSource).Length;
			}
			catch (Exception SizeEx)
			{
				// M3 fix: narrow from bare `catch {}` and add debug breadcrumb. SourceBytes stays
				// 0, which makes CheckSpaceForPush skip the pre-flight check (threshold-gated).
				Logger.LogDebug("PushFile size probe {Path} failed: {Msg}", InSource, SizeEx.Message);
			}
			if (!CheckSpaceForPush(SourceBytes, InDest))
			{
				return false;
			}

			bool ShouldCompress = bCompress || (File.Exists(InSource) && new FileInfo(InSource).Length > 65536);
			bool Result = ShouldCompress
				? FileWriteCompressed(InSource, InDest, BestCompression, bLog)
				: FileWrite(InSource, InDest, bLog);
			if (!Result && bLog > 0)
			{
				Logger.LogInformation("{bLog}> Failed to copy {InSource} to {InDest}", bLog, InSource, InDest);
				return false;
			}

			if (PreserveMTime)
			{
				PreserveSourceMTime(InSource, InDest);
			}

			if (!VerifyPushLandedOnPreV102(InDest))
			{
				return false;
			}

			/*
			if (bLog > 0)
			{
				Logger.LogInformation("{bLog}> Copied: {InSource}", bLog, InSource);
			}
			*/
			return true;
		}

		// Emit a structured diagnostic block when OpenConnection fails. Cold path (only runs
		// on failure). Checks: ADB device visibility, USB authorization state. The package
		// install check is deferred because OpenConnection doesn't know the package name yet
		// (StartServer does — that path has its own logging).
		private void LogConnectionDiagnostics(string Address, int Port)
		{
			try
			{
				string AdbList = adb.GetDevices().Trim();
				bool DeviceListed = !string.IsNullOrEmpty(Device) && AdbList.Contains(Device);
				bool Unauthorized = AdbList.Contains("unauthorized");
				bool Offline = AdbList.Contains("offline");

				if (!DeviceListed)
				{
					Logger.LogWarning("  Diagnostic: device {Device} is NOT visible to ADB. Check USB cable / wireless ADB / driver install.", Device);
					Logger.LogWarning("  Diagnostic: `adb devices` output:\n{Output}", AdbList);
				}
				else if (Unauthorized)
				{
					Logger.LogWarning("  Diagnostic: device {Device} is listed as 'unauthorized'. Accept the USB debugging prompt on the device.", Device);
				}
				else if (Offline)
				{
					Logger.LogWarning("  Diagnostic: device {Device} is listed as 'offline'. Try `adb kill-server && adb start-server`.", Device);
				}
				else if (Address == "127.0.0.1")
				{
					Logger.LogWarning("  Diagnostic: device {Device} is visible to ADB but the file server is not listening on port {Port}. The app likely isn't running with `-FileHostIP=0.0.0.0:<port>` enabled, or the package has crashed.", Device, Port);
				}
				else
				{
					Logger.LogWarning("  Diagnostic: WiFi connection to {Addr}:{Port} failed. Check the device is on the same network and the file server is bound to a reachable interface.", Address, Port);
				}
			}
			catch (Exception E)
			{
				Logger.LogDebug("LogConnectionDiagnostics threw: {Msg}", E.Message);
			}
		}

		// Mark the last error as a user-driven cancellation. Distinguishes Ctrl-C / token
		// cancellation from genuine server failures in LastError and in log output.
		// Hot-path-safe: a single record allocation per cancelled op (the cancel path itself
		// is already off the fast loop).
		private void SetCancelled(string Operation)
		{
			SetLastError(new ServerError(
				ServerErrorCategory.Cancelled,
				Operation,
				"operation cancelled by user (CancellationToken)",
				"this is not an error; the caller requested cancellation",
				null));
		}

		// Post-push verification for v<102 servers (audit finding A5).
		// v101 baseline servers don't emit a success/failure signal after FileWrite, so the
		// host's PushFile returns true even when the server-side write actually failed
		// (ENOSPC, permission denied, etc.). For v<102 connections only, follow up with a
		// FileExists check to surface silent failures. One extra round-trip per push, but
		// gated to a small and shrinking fleet of v101 baselines (phase-out).
		// v102+ servers skip this — they already report failures via the existing result code.
		private bool VerifyPushLandedOnPreV102(string DeviceDest)
		{
			if (ActiveVersion >= ServerVersion_WiFiStable)
			{
				return true;
			}
			try
			{
				if (FileExists(DeviceDest))
				{
					return true;
				}
				var Err = new ServerError(
					ServerErrorCategory.IOError,
					"PushFile (verify)",
					"v101 server reported success but destination file is not present",
					"likely silent failure (ENOSPC or permission denied); free up space and verify package install, then retry",
					null);
				SetLastError(Err);
				LogCategorizedError(DeviceDest, Err);
				return false;
			}
			catch (Exception E)
			{
				// Don't fail the push if the verification itself errored out
				Logger.LogDebug("VerifyPushLandedOnPreV102 {Path} threw: {Msg}", DeviceDest, E.Message);
				return true;
			}
		}

		// Pre-flight free-space check before a push. Gated on:
		//   1. v103+ server (QueryStorage available)
		//   2. Bytes >= PreFlightSpaceThresholdBytes (small files don't justify the round-trip)
		// Returns true to proceed, false to abort (with LastError set to StorageFull).
		// One QueryStorage round-trip per call site; PushDirectories calls this once for the
		// whole directory total, not per file, so the hot path stays cold.
		// Safety margin of 4 MB is added to account for filesystem block overhead and
		// concurrent storage writes from other apps during the transfer.
		private const long PreFlightSpaceThresholdBytes = 1024L * 1024L;     // 1 MB
		private const long PreFlightSpaceSafetyMarginBytes = 4L * 1024L * 1024L; // 4 MB

		private bool CheckSpaceForPush(long Bytes, string DestPathForLog)
		{
			if (Bytes < PreFlightSpaceThresholdBytes)
			{
				return true;
			}
			if (ActiveVersion < ServerVersion_QueryStorage)
			{
				return true;
			}
			try
			{
				var (FreeBytes, TotalBytes) = QueryStorage(DestPathForLog);
				if (FreeBytes < 0)
				{
					// QueryStorage couldn't determine — proceed without blocking
					return true;
				}
				long Required = Bytes + PreFlightSpaceSafetyMarginBytes;
				if (FreeBytes < Required)
				{
					var Err = new ServerError(
						ServerErrorCategory.StorageFull,
						"PushFile (pre-flight)",
						$"device has {FreeBytes / (1024 * 1024)} MB free; push needs {Required / (1024 * 1024)} MB",
						"free up space on the device (delete old builds, clear app cache) or push to a different partition",
						null);
					SetLastError(Err);
					LogCategorizedError(DestPathForLog, Err);
					return false;
				}
				return true;
			}
			catch (Exception E)
			{
				// Don't block the push on a flaky pre-flight check
				Logger.LogDebug("CheckSpaceForPush {Path} threw: {Msg}", DestPathForLog, E.Message);
				return true;
			}
		}

		// Sum file sizes under a directory tree. Used by PushDirectories pre-flight check.
		// Failures fall back to 0 (which skips the pre-flight via the threshold).
		private static long EstimateDirectorySize(string LocalDir)
		{
			try
			{
				long Total = 0;
				foreach (string F in Directory.EnumerateFiles(LocalDir, "*", SearchOption.AllDirectories))
				{
					try
					{
						Total += new FileInfo(F).Length;
					}
					catch
					{
						// skip unreadable files in the estimate
					}
				}
				return Total;
			}
			catch
			{
				return 0;
			}
		}

		// Reads source's local mtime and applies it to the destination via SetMTime.
		// Silent no-op on pre-v104 servers (SetMTime returns false without socket traffic).
		// Failures are debug-logged only — the push itself is still considered successful.
		private void PreserveSourceMTime(string LocalSource, string DeviceDest)
		{
			try
			{
				long MTimeMs = new DateTimeOffset(File.GetLastWriteTimeUtc(LocalSource)).ToUnixTimeMilliseconds();
				SetMTime(DeviceDest, MTimeMs);
			}
			catch (Exception E)
			{
				Logger.LogDebug("PreserveMTime {Path} failed: {Msg}", DeviceDest, E.Message);
			}
		}

		/// <summary>
		/// Pushes ONLY the top-level files in <paramref name="InSource"/> (non-recursive).
		/// Subdirectories are silently skipped. Use <see cref="PushDirectories"/> for full recursion.
		/// L2 fix: clarified behavior in doc comment + renamed loop variable from `File` to
		/// `FileEntry` to avoid shadowing <see cref="System.IO.File"/>.
		/// </summary>
		public bool PushDirectory(string InSource, string InDest, bool bCompress = false, int bLog = 0)
		{
			if (Directory.Exists(InSource))
			{
				foreach (string FileEntry in Directory.EnumerateFiles(InSource))
				{
					if (!PushFile(FileEntry, FileEntry.Replace(InSource, InDest), bCompress, bLog))
					{
						return false;
					}
				}
			}
			return true;
		}

		/// <summary>
		/// Pushes all files in <paramref name="InSource"/> and recurses into subdirectories.
		/// L2 fix: renamed loop variables from `File` / `Directory` to `FileEntry` / `DirEntry`
		/// to avoid shadowing <see cref="System.IO.File"/> / <see cref="System.IO.Directory"/>.
		/// </summary>
		public bool PushDirectories(string InSource, string InDest, bool bCompress = false, int bLog = 0)
		{
			if (Directory.Exists(InSource))
			{
				foreach (string FileEntry in Directory.EnumerateFiles(InSource))
				{
					if (!PushFile(FileEntry, FileEntry.Replace(InSource, InDest), bCompress, bLog))
					{
						return false;
					}
				}

				foreach (string DirEntry in Directory.EnumerateDirectories(InSource))
				{
					if (!PushDirectories(DirEntry, DirEntry.Replace(InSource, InDest), bCompress, bLog))
					{
						return false;
					}
				}
			}
			return true;
		}

		public bool PushFile(string InSource, string InDest, bool bCompress,
			IProgress<TransferProgress>? Progress, int FileIndex, int FileCount,
			CancellationToken Ct, int bLog = 0, bool PreserveMTime = false)
		{
			InSource = InSource.Replace("\\", "/");
			InDest = InDest.Replace("\\", "/");

			IProgress<TransferProgress>? Wrapped = Progress == null ? null :
				new Progress<TransferProgress>(
					P => Progress.Report(P with { FileIndex = FileIndex, FileCount = FileCount }));

			bool ShouldCompress = bCompress || (File.Exists(InSource) && new FileInfo(InSource).Length > 65536);
			bool Result = ShouldCompress
				? FileWriteCompressed(InSource, InDest, Wrapped, Ct, BestCompression, bLog)
				: FileWrite(InSource, InDest, Wrapped, Ct, bLog);

			if (!Result && bLog > 0)
			{
				Logger.LogInformation("{bLog}> Failed to copy {InSource} to {InDest}", bLog, InSource, InDest);
			}
			if (Result && PreserveMTime)
			{
				PreserveSourceMTime(InSource, InDest);
			}
			if (Result && !VerifyPushLandedOnPreV102(InDest))
			{
				return false;
			}
			return Result;
		}

		public bool PushDirectories(string InSource, string InDest, bool bCompress,
			IProgress<TransferProgress>? Progress, CancellationToken Ct, int bLog = 0)
		{
			if (!Directory.Exists(InSource))
			{
				return true;
			}

			// One pre-flight check covers the entire recursive push, so per-file PushFile()
			// calls below skip the threshold and avoid extra round-trips.
			long TotalBytes = EstimateDirectorySize(InSource);
			if (!CheckSpaceForPush(TotalBytes, InDest))
			{
				return false;
			}

			List<string> AllFiles = new List<string>(Directory.EnumerateFiles(InSource, "*", SearchOption.AllDirectories));
			int Total = AllFiles.Count;
			int Index = 0;
			int Successes = 0;

			bool Result = PushDirectoriesWithProgress(InSource, InDest, bCompress, Progress, Ct, bLog, Total, ref Index, ref Successes);

			// Aggregate batch summary so a CI log grep for "PushDirectories:" gets one
			// line summarizing the whole tree instead of N per-file lines.
			if (Result)
			{
				Logger.LogInformation("PushDirectories: {N}/{Total} files pushed successfully to {Dest}",
					Successes, Total, InDest);
			}
			else
			{
				var Err = LastError;
				string LastCategory = Err != null ? Err.Category.ToString() : "Unknown";
				Logger.LogError("PushDirectories: {N}/{Total} files pushed before failure (last error category: {Cat}) — see prior log lines for per-file details",
					Successes, Total, LastCategory);
			}
			return Result;
		}

		private bool PushDirectoriesWithProgress(string InSource, string InDest, bool bCompress,
			IProgress<TransferProgress>? Progress, CancellationToken Ct, int bLog, int Total, ref int Index, ref int Successes)
		{
			if (Directory.Exists(InSource))
			{
				foreach (string FileEntry in Directory.EnumerateFiles(InSource))
				{
					Index++;
					if (!PushFile(FileEntry, FileEntry.Replace(InSource, InDest), bCompress, Progress, Index, Total, Ct, bLog))
					{
						return false;
					}
					Successes++;
					if (Ct.IsCancellationRequested)
					{
						return false;
					}
				}

				foreach (string DirEntry in Directory.EnumerateDirectories(InSource))
				{
					if (!PushDirectoriesWithProgress(DirEntry, DirEntry.Replace(InSource, InDest), bCompress, Progress, Ct, bLog, Total, ref Index, ref Successes))
					{
						return false;
					}
				}
			}
			return true;
		}

		// L2 fix: loop variables renamed from `File` / `Directory` to `FileEntry` / `DirEntry`
		// to avoid shadowing `System.IO.File` / `System.IO.Directory`.
		private void AddDeployDirectories(ref List<KeyValuePair<string, string>> USBClientFiles, ref List<KeyValuePair<string, string>> WiFiClientFiles, ref bool bAlternate, string InSource, string InDest)
		{
			if (Directory.Exists(InSource))
			{
				foreach (string FileEntry in Directory.EnumerateFiles(InSource))
				{
					if (bAlternate)
					{
						WiFiClientFiles.Add(new KeyValuePair<string, string>(FileEntry, FileEntry.Replace(InSource, InDest)));
					}
					else
					{
						USBClientFiles.Add(new KeyValuePair<string, string>(FileEntry, FileEntry.Replace(InSource, InDest)));

					}
					bAlternate = !bAlternate;
				}

				foreach (string DirEntry in Directory.EnumerateDirectories(InSource))
				{
					AddDeployDirectories(ref USBClientFiles, ref WiFiClientFiles, ref bAlternate, DirEntry, DirEntry.Replace(InSource, InDest));
				}
			}
		}

		private bool bDeployThreadInterruptRequested = false;
		private bool bDeployThreadError = false;

		private void DeployThread(AndroidFileClient Client, ref List<KeyValuePair<string, string>> Files, bool bCompress, int bLog)
		{
			// Push all the WiFi client files
			foreach (KeyValuePair<string, string> Entry in Files)
			{
				if (!Client.PushFile(Entry.Key, Entry.Value, bCompress, bLog))
				{
					Volatile.Write(ref bDeployThreadError, true);
					break;
				}
				if (Volatile.Read(ref bDeployThreadInterruptRequested))
				{
					break;
				}
			}
		}

		// L2 fix: loop variable renamed from `Directory` to `DirEntry` to avoid shadowing
		// `System.IO.Directory`. The outer parameter `Directories` (the list) is unchanged.
		private void AddSourceDirectories(ref List<string> Directories, string InSource, string InDest)
		{
			if (Directory.Exists(InSource))
			{
				foreach (string DirEntry in Directory.EnumerateDirectories(InSource))
				{
					AddSourceDirectories(ref Directories, DirEntry, DirEntry.Replace(InSource, InDest));
				}
				string Entry = InDest.Replace("\\", "/");
				int LastIndex = Directories.Count - 1;
				if (LastIndex < 0 || !Directories[LastIndex].StartsWith(Entry))
				{
					Directories.Add(Entry);
				}
			}
		}

		public bool Deploy(HashSet<string> EntriesToDeploy, string SourceDir, string DestDir, bool bCompress = false, bool bLog = false, bool bReportStats = true, AndroidFileClient? WiFiClient = null)
		{
			bool Result = true;
			int logId = bLog ? 1 : 0;

			// Pre-flight: check device has enough free space before touching any files
			long TotalDeployBytes = 0;
			foreach (string Entry in EntriesToDeploy)
			{
				if (File.Exists(Entry))
				{
					TotalDeployBytes += new FileInfo(Entry).Length;
				}
			}
			var (FreeBytes, TotalBytes) = QueryStorage(DestDir);
			if (FreeBytes >= 0)
			{
				string FreeStr = $"{FreeBytes / (1024 * 1024):N0} MB free of {TotalBytes / (1024 * 1024):N0} MB";
				if (FreeBytes < TotalDeployBytes)
				{
					Logger.LogError("Insufficient storage on device: need {Need:N0} MB, only {Free} — free up space and retry.",
						TotalDeployBytes / (1024 * 1024), FreeStr);
					return false;
				}
				Logger.LogInformation("Device storage: {Free}; deploy payload: {Need:N0} MB", FreeStr, TotalDeployBytes / (1024 * 1024));
			}

			Stopwatch totalwatch = System.Diagnostics.Stopwatch.StartNew();
			Stopwatch stopwatch = System.Diagnostics.Stopwatch.StartNew();

			// pre-create the directories (send only deepest)
			List<string> Directories = new List<string>();
			foreach (string Entry in EntriesToDeploy)
			{
				string RemotePath = Entry.Replace(SourceDir, DestDir).Replace("\\", "/");

				FileAttributes attributes = File.GetAttributes(Entry);
				if ((attributes & FileAttributes.Directory) == FileAttributes.Directory)
				{
					AddSourceDirectories(ref Directories, Entry, RemotePath);
				}
				else
				{
					Directories.Add((Path.GetDirectoryName(RemotePath) ?? "").Replace("\\", "/"));
				}
			}
			foreach (string Entry in Directories)
			{
				DirCreate(Entry);
			}

			stopwatch.Stop();
			var ElapsedMs = stopwatch.ElapsedMilliseconds;
			if (bReportStats)
			{
				Logger.LogInformation("Time to create directories:  {0:N3}s", (float)(ElapsedMs / 1000.0));
			}

			Stats_Clear();
			Batch_Start();
			try
			{

			stopwatch.Restart();

			if (WiFiClient != null)
			{
				WiFiClient.Stats_Clear(false);
				WiFiClient.Batch_Start();

				// collect all the files into two lists, one for each client
				List<KeyValuePair<string, string>> USBClientFiles = new List<KeyValuePair<string, string>>();
				List<KeyValuePair<string, string>> WiFiClientFiles = new List<KeyValuePair<string, string>>();
				bool bAlternate = false;

				foreach (string Entry in EntriesToDeploy)
				{
					string RemotePath = Entry.Replace(SourceDir, DestDir).Replace("\\", "/");

					FileAttributes attributes = File.GetAttributes(Entry);
					if ((attributes & FileAttributes.Directory) == FileAttributes.Directory)
					{
						AddDeployDirectories(ref USBClientFiles, ref WiFiClientFiles, ref bAlternate, Entry, RemotePath);
					}
					else
					{
						if (bAlternate)
						{
							WiFiClientFiles.Add(new KeyValuePair<string, string>(Entry, RemotePath));
						}
						else
						{
							USBClientFiles.Add(new KeyValuePair<string, string>(Entry, RemotePath));

						}
						bAlternate = !bAlternate;
					}
				}

				Thread WiFiDeployThread = new Thread(() => DeployThread(WiFiClient, ref WiFiClientFiles, bCompress, bLog ? 2 : 0))
				{
					Name = "WiFiDeployThread"
				};

				bDeployThreadInterruptRequested = false;
				Volatile.Write(ref bDeployThreadError, false);

				WiFiDeployThread.Start();

				// Push all the USB client files
				foreach (KeyValuePair<string, string> Entry in USBClientFiles)
				{
					if (!PushFile(Entry.Key, Entry.Value, bCompress, logId))
					{
						Volatile.Write(ref bDeployThreadInterruptRequested, true);
						Result = false;
						break;
					}
					if (Volatile.Read(ref bDeployThreadError))
					{
						Result = false;
						break;
					}
				}

				// Wait for WiFi thread to finish
				WiFiDeployThread.Join();

				WiFiClient.Batch_Stop();
				Stats_Combine(WiFiClient);
			}
			else
			{
				// push all files on USB
				foreach (string Entry in EntriesToDeploy)
				{
					string RemotePath = Entry.Replace(SourceDir, DestDir).Replace("\\", "/");

					FileAttributes attributes = File.GetAttributes(Entry);
					if ((attributes & FileAttributes.Directory) == FileAttributes.Directory)
					{
						if (!PushDirectories(Entry, RemotePath, bCompress, logId))
						{
							Result = false;
							break;
						}
					}
					else
					{
						if (!PushFile(Entry, RemotePath, bCompress, logId))
						{
							Result = false;
							break;
						}
					}
				}
			}

			// time to batch (if buffer wasn't flushed)
			stopwatch.Stop();

			// this code will be removed if TimeBatching is false but will give an unreachable code warning
			#pragma warning disable
			if (TimeBatching)
			{
				if (bReportStats)
				{
					ElapsedMs = stopwatch.ElapsedMilliseconds;
					Logger.LogInformation("Time to build batch:  {0:N3}s", (float)(ElapsedMs / 1000.0));
				}
				Stats_Stopwatch.Stop();
				Stats_StartStopwatch();
			}
			#pragma warning restore

			}
			finally
			{
				// stop and flush batch buffer — always runs even if Deploy() exits early
				Batch_Stop();
			}

			// this causes a sync so totalwatch is valid
			Query("^^");
			totalwatch.Stop();

			if (bReportStats)
			{
				Stats_Report();

				ElapsedMs = totalwatch.ElapsedMilliseconds;
				Logger.LogInformation("Total time to Deploy AFS:  {0:N3}s", (float)(ElapsedMs / 1000.0));
			}

			return Result;
		}

		/*
		public void TestOptimizePath()
		{
			Logger.LogInformation("{Arg0}", OptimizePath("/storage/emulated/0/Android/data/com.epicgames.SaveTest/files/UE4Game/SaveTest/Manifest_DebugFiles_Android.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("/storage/emulated/0/Android/data/com.epicgames.SaveTest/files/UE4Game/SaveTest/DataDrivenPlatformInfo.ini"));
			Logger.LogInformation("{Arg0}", OptimizePath("/storage/emulated/0/Android/data/com.epicgames.SaveTest/files/UE4Game/SaveTest/Engine/Config/Layouts/DefaultLayout.ini"));
			Logger.LogInformation("{Arg0}", OptimizePath("/storage/emulated/0/Android/data/com.epicgames.SaveTest/files/UE4Game/SaveTest/Engine/Content/ArtTools/RenderToTexture/Materials/Debug/M_Emissive_Color.uasset"));

			Logger.LogInformation("{Arg0}", OptimizePath("/storage/0/emulated/commandfile.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("/storage/0/emulated/123.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("/storage/0/emulated/game/123.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("/storage/0/emulated/every.txt"));

			Logger.LogInformation("{Arg0}", OptimizePath("^commandfile"));
			Logger.LogInformation("{Arg0}", OptimizePath("^commandfile"));

			Logger.LogInformation("{Arg0}", OptimizePath("^ext/z.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^ext/abc.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^ext/cde.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^ext/1/abc.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^ext/1/2/abc.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^ext/xyz.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^ext/1/2/stu.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^ext/1/wer.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^int/1/2/stu.txt"));
			Logger.LogInformation("{Arg0}", OptimizePath("^int/1/abc.txt"));
		}
		*/

		// Threshold for classifying USB as 3.x (>=80 MB/s) vs 2.0 (<80 MB/s).
		public const double UsbThresholdUsb3Mbps = 80.0;

		/// <summary>
		/// Sends <paramref name="TestBytes"/> zero bytes to the device using command 29 (FileWriteNull).
		/// The device discards the data without writing to disk. Used for pure transport speed testing.
		/// Returns the device-reported result size (0 on success, -1 on failure).
		/// </summary>
		public long FileWriteNull(int TestBytes)
		{
			byte[] ParamMessage = Encoding.UTF8.GetBytes("\0");
			long ParamSize = ParamMessage.Length + TestBytes;
			byte[] CmdPacket = CommandPacket(Command_FileWriteNull, ParamSize);
			SocketSend(false, CmdPacket);
			SocketSend(false, ParamMessage);

			byte[] ZeroBuf = System.Buffers.ArrayPool<byte>.Shared.Rent(FILE_BUFFERSIZE);
			try
			{
				Array.Clear(ZeroBuf, 0, FILE_BUFFERSIZE);
				int Remaining = TestBytes;
				while (Remaining > 0)
				{
					int Chunk = Math.Min(Remaining, FILE_BUFFERSIZE);
					SocketSend(false, ZeroBuf, Chunk);
					Remaining -= Chunk;
				}
			}
			finally
			{
				System.Buffers.ArrayPool<byte>.Shared.Return(ZeroBuf);
			}
			long NullResult = ResultSize();
			if (NullResult < 0)
			{
				// Consume the error string so the socket stays in sync for the next speed test iteration
				GetStringResult();
			}
			return NullResult;
		}

		/// <summary>
		/// Writes a 1 MB payload to ^int/.__uaft_speedtest repeatedly to measure throughput.
		/// Android needs 3 warm-up transfers (not 1) before its I/O path reaches steady state —
		/// the first 2–3 transfers are slow due to JIT, file-cache, and WiFi connection ramp-up.
		/// After 3 discarded warmup runs, takes the median of 3 timed runs.
		/// Returns 0 on failure. Call from a background Task after OpenConnection succeeds.
		/// </summary>
		public double SpeedTestMbps(string Label = "USB", int TimedRuns = 5)
		{
			const int TestBytes = FILE_BUFFERSIZE; // 1 MB
			// Null writes are ~50x faster than disk writes, so USB needs more warmup iterations
			// to ramp up to steady state (USB link needs bytes, not time).
			bool UseNull = ActiveVersion >= ServerVersion_WriteNull;
			int WarmupRuns = UseNull ? 8 : 3;
			string? TempFile = UseNull ? null : Path.Combine(Path.GetTempPath(), "uaft_speedtest.bin");
			string? RemotePath = UseNull ? null : "^int/.__uaft_speedtest";
			if (!UseNull)
			{
				using (FileStream Fs = File.Create(TempFile!)) { Fs.SetLength(TestBytes); }
			}
			try
			{
				// Warmup runs: Android JIT and WiFi ramp-up take 2–3 transfers to reach steady state.
				for (int W = 0; W < WarmupRuns; W++)
				{
					bool WarmOk = UseNull ? FileWriteNull(TestBytes) >= 0 : FileWrite(TempFile!, RemotePath!);
					if (!WarmOk)
					{
						Logger.LogWarning("SpeedTest {Label}: warmup run {W} failed — aborting.", Label, W + 1);
						if (!UseNull)
						{
							FileDelete(RemotePath!);
						}
						return 0;
					}
				}
				double[] Samples = new double[TimedRuns];
				for (int I = 0; I < TimedRuns; I++)
				{
					var Sw = Stopwatch.StartNew();
					bool Ok = UseNull ? FileWriteNull(TestBytes) >= 0 : FileWrite(TempFile!, RemotePath!);
					Sw.Stop();
					if (!Ok || Sw.Elapsed.TotalSeconds < 0.0001)
					{
						Logger.LogWarning("SpeedTest {Label}: run {Run} failed in {Elapsed:F3}s — aborting.", Label, I + 1, Sw.Elapsed.TotalSeconds);
						if (!UseNull)
						{
							FileDelete(RemotePath!);
						}
						return 0;
					}
					Samples[I] = (TestBytes / (1024.0 * 1024.0)) / Sw.Elapsed.TotalSeconds;
				}
				if (!UseNull)
				{
					FileDelete(RemotePath!);
				}
				Array.Sort(Samples);
				double Mbps = Samples[TimedRuns / 2]; // median
				string SampleStr = string.Join(", ", Array.ConvertAll(Samples, S => S.ToString("F1")));
				Logger.LogInformation("SpeedTest {Label}: {Mbps:F1} MB/s (runs: {Runs})", Label, Mbps, SampleStr);
				return Mbps;
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("SpeedTest {Label}: exception — {Message}", Label, Ex.Message);
				return 0;
			}
			finally
			{
				if (!UseNull)
				{
					try
					{
						File.Delete(TempFile!);
					}
					catch (Exception CleanupEx)
					{
						// M3 fix: narrow from bare `catch {}`. Cleanup failure is non-fatal but
						// shouldn't be invisible — debug-log so we have a breadcrumb.
						Logger.LogDebug("SpeedTest temp-file cleanup {Path} failed: {Msg}", TempFile, CleanupEx.Message);
					}
				}
			}
		}

		/// <summary>
		/// Runs a single timed write of TestMB megabytes to measure throughput.
		/// No warmup. Returns MB/s, or 0 on failure.
		/// Files >1 MB route through FileWriteHandshake (more realistic than 1 MB).
		/// </summary>
		public double SpeedTestSingleRunMbps(string Label = "USB", int TestMB = 4)
		{
			int TestBytes = TestMB * 1024 * 1024;
			if (ActiveVersion >= ServerVersion_WriteNull)
			{
				var Sw = Stopwatch.StartNew();
				long Result = FileWriteNull(TestBytes);
				Sw.Stop();
				if (Result < 0 || Sw.Elapsed.TotalSeconds < 0.0001)
				{
					Logger.LogWarning("SpeedTestSingle {Label}: failed in {Elapsed:F3}s", Label, Sw.Elapsed.TotalSeconds);
					return 0;
				}
				double Mbps = (TestBytes / (1024.0 * 1024.0)) / Sw.Elapsed.TotalSeconds;
				Logger.LogInformation("SpeedTestSingle {Label}: {Mbps:F1} MB/s ({TestMB} MB)", Label, Mbps, TestMB);
				// Pace the USB link to prevent thermal throttling on sustained calls.
				// Without disk I/O, null writes can sustain 200 MB/s continuously, which
				// heats the device USB controller and degrades subsequent measurements.
				// L3 fix: comment said 80 ms but the code was 40 ms; the 40 ms cadence matches
				// the iOS-side pacing memo, so updating the comment to match (not the constant).
				// Enforce a minimum 40 ms interval (~100 MB/s floor for a 4 MB sample).
				const int MinIntervalMs = 40;
				int ElapsedMs = (int)Sw.Elapsed.TotalMilliseconds;
				if (ElapsedMs < MinIntervalMs)
				{
					Thread.Sleep(MinIntervalMs - ElapsedMs);
				}
				return Mbps;
			}
			string TempFile = Path.Combine(Path.GetTempPath(), "uaft_speedtest_single.bin");
			try
			{
				using (FileStream Fs = File.Create(TempFile)) { Fs.SetLength(TestBytes); }
				ResetBaseDir();
				string RemotePath = "^int/.__uaft_speedtest";
				var Sw = Stopwatch.StartNew();
				bool Ok = FileWrite(TempFile!, RemotePath!);
				Sw.Stop();
				FileDelete(RemotePath);
				if (!Ok || Sw.Elapsed.TotalSeconds < 0.0001)
				{
					Logger.LogWarning("SpeedTestSingle {Label}: write failed in {Elapsed:F3}s", Label, Sw.Elapsed.TotalSeconds);
					return 0;
				}
				double Mbps = (TestBytes / (1024.0 * 1024.0)) / Sw.Elapsed.TotalSeconds;
				Logger.LogInformation("SpeedTestSingle {Label}: {Mbps:F1} MB/s ({TestMB} MB)", Label, Mbps, TestMB);
				return Mbps;
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("SpeedTestSingle {Label}: exception — {Message}", Label, Ex.Message);
				return 0;
			}
			finally
			{
				// M3 fix: narrow from bare `catch {}`; non-fatal cleanup still gets a breadcrumb.
				try { File.Delete(TempFile); }
				catch (Exception CleanupEx)
				{
					Logger.LogDebug("SpeedTestSingle temp-file cleanup {Path} failed: {Msg}", TempFile, CleanupEx.Message);
				}
			}
		}

		/// <summary>
		/// Attempts to open a second connection to the same device over WiFi (direct IP, no ADB forward).
		/// Returns null if ^ip is empty, listener not active on WiFi, or connection fails.
		/// </summary>
		public AndroidFileClient? TryOpenWifiClient()
		{
			// v101 server has a bug where CloseConnection() causes the WiFi server thread to crash and
			// leak its ServerSocket, making the WiFi port unavailable until the app restarts. Skip WiFi
			// on old servers to avoid breaking the device's file server for the rest of the session.
			if (ActiveVersion < ServerVersion_WiFiStable)
			{
				return null;
			}
			string IpAddr = Query("^ip");
			if (string.IsNullOrWhiteSpace(IpAddr))
			{
				return null;
			}
			GetListenStatus(Device, ServerPort, out _, out bool BWifi, out string WifiAddr);
			if (!BWifi || string.IsNullOrWhiteSpace(WifiAddr))
			{
				return null;
			}
			// Fast subnet check — if the device WiFi address is not reachable from any local
			// network interface, skip the attempt rather than waiting for a 30-second TCP timeout.
			if (!IsPortReachable(WifiAddr, ServerPort))
			{
				Logger.LogWarning("WiFi address {WifiAddr} not reachable on port {Port} within 500 ms — skipping WiFi connection.", WifiAddr, ServerPort);
				return null;
			}

			// Use WifiAddr from GetListenStatus (actual bound address from ss/netstat) rather
			// than ^ip, which can report a stale or wrong network interface.
			var WifiClient = new AndroidFileClient(Device, ServerPort);
			WifiClient.SetActive(ActivePackageName, ActiveToken, WifiAddr);
			if (!WifiClient.OpenConnection(WifiAddr, ReuseExistingForward: true))
			{
				WifiClient.CloseConnection();
				return null;
			}
			return WifiClient;
		}

		/// <summary>
		/// Returns true if the remote host accepts a TCP connection on the given port within TimeoutMs.
		/// Used as a fast pre-check before attempting a WiFi connection — avoids the 30-second
		/// socket timeout when the device is unreachable.
		/// </summary>
		private static bool IsPortReachable(string IpAddr, int Port, int TimeoutMs = 500)
		{
			try
			{
				using Socket S = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp);
				S.Blocking = false;
				try
				{
					S.Connect(new IPEndPoint(IPAddress.Parse(IpAddr), Port));
				}
				catch (SocketException Se) when
					(Se.SocketErrorCode == SocketError.WouldBlock ||
					 Se.SocketErrorCode == SocketError.InProgress)
				{
					// Expected for non-blocking connect — poll below determines outcome.
				}
				bool Writable = S.Poll(TimeoutMs * 1000, SelectMode.SelectWrite);
				bool HasError = S.Poll(0, SelectMode.SelectError);
				return Writable && !HasError;
			}
			catch (Exception ReachEx)
			{
				// M3 fix: narrow from bare `catch`. Reachability probe failure is non-fatal —
				// caller treats false as "skip WiFi" — but a breadcrumb helps when triaging.
				Logger.LogDebug("IsPortReachable {Addr}:{Port} failed: {Msg}", IpAddr, Port, ReachEx.Message);
				return false;
			}
		}

		/// <summary>
		/// Builds a human-readable connection label, e.g. "USB 3.x (312 MB/s)" or "USB 2.0 + WiFi (41 MB/s)".
		/// </summary>
		public static string BuildConnectionLabel(double UsbMbps, double WifiMbps)
		{
			string UsbLabel = UsbMbps >= UsbThresholdUsb3Mbps ? "USB 3.x" : "USB 2.0";
			if (WifiMbps > 0)
			{
				string UsbSpeed = UsbMbps > 0 ? $" ({UsbMbps:F0} MB/s)" : "";
				return $"{UsbLabel}{UsbSpeed} + WiFi ({WifiMbps:F0} MB/s)";
			}
			if (UsbMbps > 0)
			{
				return $"{UsbLabel} ({UsbMbps:F0} MB/s)";
			}
			return UsbLabel;
		}

		/// <summary>
		/// Distributes WorkItems across UsbClient (always) and WifiClient (if non-null) using work-stealing.
		/// The faster connection naturally handles more files. Returns false if any transfer failed.
		/// </summary>
		public static bool RunDualTransfer<T>(
			AndroidFileClient UsbClient,
			AndroidFileClient? WifiClient,
			IReadOnlyList<T> WorkItems,
			Func<AndroidFileClient, T, int, int, bool> FileAction,
			CancellationToken Ct = default)
		{
			var Queue = new ConcurrentQueue<(T Item, int Index)>();
			for (int I = 0; I < WorkItems.Count; I++)
			{
				Queue.Enqueue((WorkItems[I], I));
			}
			int Total = WorkItems.Count;
			int Completed = 0;
			int FailCount = 0;

			void Worker(AndroidFileClient Client)
			{
				while (!Ct.IsCancellationRequested && Queue.TryDequeue(out var Entry))
				{
					int Idx = Interlocked.Increment(ref Completed);
					bool Ok = FileAction(Client, Entry.Item, Idx, Total);
					if (!Ok)
					{
						// One retry on the same connection (handles transient network hiccups).
						Ok = FileAction(Client, Entry.Item, Idx, Total);
					}
					if (!Ok)
					{
						Interlocked.Increment(ref FailCount);
					}
				}
			}

			if (WifiClient != null)
			{
				var WifiThread = new Thread(() => Worker(WifiClient));
				WifiThread.IsBackground = true;
				WifiThread.Start();
				Worker(UsbClient);
				WifiThread.Join();
			}
			else
			{
				Worker(UsbClient);
			}
			return FailCount == 0;
		}


		// ─── IDeviceFileClient explicit interface implementations ────────────────
		// Adapts method signatures that differ between the public API and the interface.

		// IDeviceFileClient.DirList* forwarders: DirList prepends "SA:" because the public
		// DirList(Path) overload expects the storage-anchor prefix that the Android server uses
		// for path resolution. DirListFlat does not require this prefix on the Android wire.
		// Callers MUST NOT pre-prepend "SA:" — the forwarder adds it.
		string? IDeviceFileClient.DirList(string Path)
		{
			// Interface callers expect size+attributes format; prepend "SA:" for Android protocol.
			return DirList("SA:" + Path);
		}

		string? IDeviceFileClient.DirListFlat(string Path) => DirListFlat(Path);

		bool IDeviceFileClient.DirCreate(string Path, out string? Error) => DirCreate(Path, out Error);
		bool IDeviceFileClient.DirDelete(string Path, out string? Error) => DirDelete(Path, out Error);
		bool IDeviceFileClient.DirDeleteRecurse(string Path, out string? Error) => DirDeleteRecurse(Path, out Error);

		bool IDeviceFileClient.FileDelete(string Path, out string? Error) => FileDelete(Path, out Error);
		bool IDeviceFileClient.FileMove(string From, string To, out string? Error) => FileMove(From, To, out Error);
		bool IDeviceFileClient.FileCopy(string From, string To, out string? Error) => FileCopy(From, To, out Error);

		bool IDeviceFileClient.FileRead(string Src, string Dst) => FileRead(Src, Dst);

		bool IDeviceFileClient.FileRead(string Src, Stream Dst, IProgress<TransferProgress>? Progress,
			CancellationToken Ct, Action<long>? OnSizeKnown, Action<long>? OnMTimeKnown)
			=> FileRead(Src, Dst, Progress, Ct, OnSizeKnown, OnMTimeKnown: OnMTimeKnown);

		bool IDeviceFileClient.FileWrite(string Src, string Dst) => FileWrite(Src, Dst, 0);
		bool IDeviceFileClient.FileWrite(Stream Src, long Size, string Dst) => FileWrite(Src, Size, Dst, 0);

		double IDeviceFileClient.SpeedTestMbps(string Label, int TimedRuns) => SpeedTestMbps(Label, TimedRuns);
		double IDeviceFileClient.SpeedTestSingleRunMbps(string Label, int TestMB) => SpeedTestSingleRunMbps(Label, TestMB);

		string? IDeviceFileClient.DirList(string Path, string Options) => DirList("SA:" + Path, Options);
		string? IDeviceFileClient.DirListFlat(string Path, string Options) => DirListFlat(Path, Options);
		bool IDeviceFileClient.SetMTime(string Path, long MTimeMs) => SetMTime(Path, MTimeMs);
	}
}
