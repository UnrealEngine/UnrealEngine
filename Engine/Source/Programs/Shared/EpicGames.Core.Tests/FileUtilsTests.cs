// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;
using Microsoft.Win32.SafeHandles;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests
{
	sealed class CapturingLogger : ILogger
	{
		public List<(LogLevel Level, string Message)> Entries { get; } = [];
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			=> Entries.Add((logLevel, formatter(state, exception)));
	}

	[TestClass]
	public class FileUtilsTest
	{
		private readonly DirectoryReference _tempDir;

		public FileUtilsTest()
		{
			_tempDir = CreateTempDir();
		}

		[TestMethod]
		public void ForceDeleteDirectoryNormalPath()
		{
			string subDir = Path.Join(_tempDir.FullName, "Foo");
			Directory.CreateDirectory(subDir);
			FileUtils.ForceDeleteDirectory(subDir);
			Assert.IsFalse(Directory.Exists(subDir));
		}

		[TestMethod]
		public void ForceDeleteDirectoryLongPath()
		{
			string subDir = CreateSubDirWithLongPath();
			FileUtils.ForceDeleteDirectory(subDir);
			Assert.IsFalse(Directory.Exists(subDir));
		}

		[TestMethod]
		public void ForceDeleteDirectoryContentsNormalPath()
		{
			string subDir = Path.Join(_tempDir.FullName, "Foo");
			Directory.CreateDirectory(subDir);
			string filePath = Path.Join(subDir, "file.txt");
			File.WriteAllText(filePath, "placeholder");

			FileUtils.ForceDeleteDirectoryContents(subDir);
			Assert.IsTrue(Directory.Exists(subDir));
			Assert.IsFalse(File.Exists(filePath));
		}

		[TestMethod]
		public void ForceDeleteDirectoryContentsLongPath()
		{
			string subDir = CreateSubDirWithLongPath();
			string filePath = Path.Join(subDir, "file.txt");
			File.WriteAllText(filePath, "placeholder");

			FileUtils.ForceDeleteDirectoryContents(subDir);
			Assert.IsTrue(Directory.Exists(subDir));
			Assert.IsFalse(File.Exists(filePath));
		}

		[TestCleanup]
		public void RemoveTempDir()
		{
			if (Directory.Exists(_tempDir.FullName))
			{
				Directory.Delete(_tempDir.FullName, true);
			}
		}

		private string CreateSubDirWithLongPath()
		{
			const string LongDirNameA = "ThisIsAVeryLongDirectoryName";
			const string LongDirNameB = "AnotherLongDirectoryNameThatIsUsed";
			string subDir = Path.Join(_tempDir.FullName, "Foo", LongDirNameA, LongDirNameB, LongDirNameA, LongDirNameB, LongDirNameA, LongDirNameB, LongDirNameA, LongDirNameB);
			Assert.IsTrue(subDir.Length > 260, "Longer than Windows MAX_PATH");
			Directory.CreateDirectory(subDir);
			return subDir;
		}

		internal static DirectoryReference CreateTempDir()
		{
			string tempDir = Path.Join(Path.GetTempPath(), "epicgames-core-tests-" + Guid.NewGuid().ToString()[..8]);
			Directory.CreateDirectory(tempDir);
			return new DirectoryReference(tempDir);
		}
	}

	[TestClass]
	[SupportedOSPlatform("windows")]
	public class FileUtilsWindowsTest
	{
		private readonly DirectoryReference _tempDir = FileUtilsTest.CreateTempDir();

		[TestInitialize]
		public void CheckWindows()
		{
			if (!OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("This test only runs on Windows");
			}
		}

		[TestCleanup]
		public void RemoveTempDir()
		{
			if (Directory.Exists(_tempDir.FullName))
			{
				Directory.Delete(_tempDir.FullName, true);
			}
		}

		[TestMethod]
		public void ForceDeleteDirectory_LockedFile_IncludesLockInfo()
		{
			string subDir = Path.Join(_tempDir.FullName, "LockedDir");
			Directory.CreateDirectory(subDir);
			string tempFile = Path.Join(subDir, "locked_file.txt");
			File.WriteAllText(tempFile, "test content");

			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			try
			{
				using FileStream lockedStream = new(tempFile, FileMode.Open, FileAccess.Read, FileShare.None);
				WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(() => FileUtils.ForceDeleteDirectory(subDir));

				// Verify the exception includes process ID, image path, and command line of the locking process
				string msg = ex.Message;
				Assert.Contains("locked_file.txt", msg, StringComparison.Ordinal);
				Assert.Contains("Processes with open handles", msg, StringComparison.Ordinal);
				Assert.Contains($"{Environment.ProcessId} (this process): ", msg, StringComparison.Ordinal);
				Assert.Contains("Command line:", msg, StringComparison.Ordinal);
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
			}
		}

		[TestMethod]
		public void ForceDeleteFileWin32_NormalFile_Deleted()
		{
			string filePath = Path.Join(_tempDir.FullName, "normal.txt");
			File.WriteAllText(filePath, "content");
			FileUtils.ForceDeleteFileWin32(filePath);
			Assert.IsFalse(File.Exists(filePath));
		}

		[TestMethod]
		public void ForceDeleteFileWin32_NonExistentFile_NoThrow()
		{
			string filePath = Path.Join(_tempDir.FullName, "does_not_exist.txt");
			FileUtils.ForceDeleteFileWin32(filePath);
		}

		[TestMethod]
		public void ForceDeleteFileWin32_ReadOnlyFile_Deleted()
		{
			string filePath = Path.Join(_tempDir.FullName, "readonly.txt");
			File.WriteAllText(filePath, "content");
			File.SetAttributes(filePath, FileAttributes.ReadOnly);
			FileUtils.ForceDeleteFileWin32(filePath);
			Assert.IsFalse(File.Exists(filePath));
		}

		[TestMethod]
		public void ForceDeleteFileWin32_LockedFile_ThrowsWithLockInfo()
		{
			string filePath = Path.Join(_tempDir.FullName, "locked.txt");
			File.WriteAllText(filePath, "content");

			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			try
			{
				using FileStream lockedStream = new(filePath, FileMode.Open, FileAccess.Read, FileShare.None);
				WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(() => FileUtils.ForceDeleteFileWin32(filePath));

				string msg = ex.Message;
				Assert.Contains("locked.txt", msg, StringComparison.Ordinal);
				Assert.Contains("Processes with open handles", msg, StringComparison.Ordinal);
				Assert.Contains($"{Environment.ProcessId} (this process): ", msg, StringComparison.Ordinal);
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
			}
		}

		[DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
		static extern SafeFileHandle CreateFileW(string lpFileName, uint dwDesiredAccess, uint dwShareMode, IntPtr lpSecurityAttributes, uint dwCreationDisposition, uint dwFlagsAndAttributes, IntPtr hTemplateFile);

		static SafeFileHandle HoldDirectoryHandle(string path)
		{
			SafeFileHandle handle = CreateFileW(path, 0x80000000 /* GENERIC_READ */, 0x01 /* FILE_SHARE_READ */, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0x02000000 /* FILE_FLAG_BACKUP_SEMANTICS */, IntPtr.Zero);
			Assert.IsFalse(handle.IsInvalid, $"Failed to open directory handle on {path}");
			return handle;
		}

		static void AssertDiagnosticInfo(string message)
		{
			Assert.IsTrue(
				message.Contains("Directory is empty but could not be removed", StringComparison.Ordinal)
				|| message.Contains("Processes with open handles", StringComparison.Ordinal)
				|| message.Contains("Failed to gather lock diagnostics", StringComparison.Ordinal),
				$"Expected diagnostic info in message but got: {message}");
		}

		[TestMethod]
		public void ForceDeleteDirectory_ReadOnlySubdirectory_Deleted()
		{
			string subDir = Path.Join(_tempDir.FullName, "Parent");
			string childDir = Path.Join(subDir, "ReadOnlyChild");
			Directory.CreateDirectory(childDir);
			File.SetAttributes(childDir, File.GetAttributes(childDir) | FileAttributes.ReadOnly);

			FileUtils.ForceDeleteDirectory(subDir);
			Assert.IsFalse(Directory.Exists(subDir));
		}

		[TestMethod]
		public void ForceDeleteDirectory_ReadOnlyDirectory_Deleted()
		{
			string subDir = Path.Join(_tempDir.FullName, "ReadOnlyDir");
			Directory.CreateDirectory(subDir);
			File.SetAttributes(subDir, File.GetAttributes(subDir) | FileAttributes.ReadOnly);

			FileUtils.ForceDeleteDirectory(subDir);
			Assert.IsFalse(Directory.Exists(subDir));
		}

		[TestMethod]
		public void ForceDeleteDirectory_OpenDirectoryHandle_ThrowsWithDiagnostics()
		{
			string subDir = Path.Join(_tempDir.FullName, "HandleDir");
			Directory.CreateDirectory(subDir);

			using SafeFileHandle _ = HoldDirectoryHandle(subDir);

			WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(() => FileUtils.ForceDeleteDirectory(subDir));
			AssertDiagnosticInfo(ex.Message);
		}

		[TestMethod]
		public void ForceDeleteFileWin32_PrefixedPath_LockedFile_GathersLockInfo()
		{
			// Lock info is gathered for \\?\-prefixed paths too.
			string filePath = Path.Join(_tempDir.FullName, "prefixed_locked.txt");
			File.WriteAllText(filePath, "x");
			string prefixed = @"\\?\" + filePath;

			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			try
			{
				using FileStream _ = new(filePath, FileMode.Open, FileAccess.Read, FileShare.None);
				WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(
					() => FileUtils.ForceDeleteFileWin32(prefixed));

				Assert.Contains("Processes with open handles", ex.Message, StringComparison.Ordinal);
				Assert.Contains($"{Environment.ProcessId} (this process): ", ex.Message, StringComparison.Ordinal);
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
			}
		}

		[TestMethod]
		public void ForceDeleteFileWin32_TransientLock_RetriesThenDeletes()
		{
			string filePath = Path.Join(_tempDir.FullName, "transient.txt");
			File.WriteAllText(filePath, "x");

			using ManualResetEventSlim acquired = new(false);
			using ManualResetEventSlim release = new(false);

			Task locker = Task.Run(() =>
			{
				using FileStream fs = new(filePath, FileMode.Open, FileAccess.Read, FileShare.None);
				acquired.Set();
				release.Wait();
			});
			Assert.IsTrue(acquired.Wait(TimeSpan.FromSeconds(30)));

			int retryCount = 0;
			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			FileUtils.s_betweenRetriesHook.Value = () =>
			{
				if (Interlocked.Increment(ref retryCount) == 1)
				{
					release.Set();
					locker.Wait(TimeSpan.FromSeconds(30));
				}
			};
			try
			{
				FileUtils.ForceDeleteFileWin32(filePath);
				Assert.IsFalse(File.Exists(filePath));
				Assert.IsGreaterThanOrEqualTo(1, retryCount);
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
				FileUtils.s_betweenRetriesHook.Value = null;
			}
		}

		[TestMethod]
		public void TryPosixDeleteFileWin32_NormalFile_Unlinks()
		{
			string filePath = Path.Join(_tempDir.FullName, "posix_normal.txt");
			File.WriteAllText(filePath, "content");

			bool result = FileUtils.TryPosixDeleteFileWin32(filePath, out int errorCode);

			Assert.IsTrue(result, $"POSIX-delete returned false with error {errorCode}");
			Assert.AreEqual(0, errorCode);
			Assert.IsFalse(File.Exists(filePath));
		}

		[TestMethod]
		public void ForceDeleteFileWin32_PosixFallback_AlsoFails_AnnotatesThrow()
		{
			string filePath = Path.Join(_tempDir.FullName, "posix_failure.txt");
			File.WriteAllText(filePath, "x");

			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			try
			{
				using FileStream _ = new(filePath, FileMode.Open, FileAccess.Read, FileShare.None);
				WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(
					() => FileUtils.ForceDeleteFileWin32(filePath, usePosixFallback: true));

				StringAssert.Contains(ex.Message, "POSIX-delete fallback attempted; failed with error", StringComparison.Ordinal);
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
			}
		}

		[TestMethod]
		public void ForceDeleteFileWin32_NoPosixFallback_NoAnnotation()
		{
			string filePath = Path.Join(_tempDir.FullName, "no_posix_annotation.txt");
			File.WriteAllText(filePath, "x");

			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			try
			{
				using FileStream _ = new(filePath, FileMode.Open, FileAccess.Read, FileShare.None);
				WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(
					() => FileUtils.ForceDeleteFileWin32(filePath, usePosixFallback: false));

				Assert.IsFalse(ex.Message.Contains("POSIX-delete fallback attempted", StringComparison.Ordinal),
					$"Default usePosixFallback=false should not invoke POSIX path. Message was: {ex.Message}");
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
			}
		}

		[TestMethod]
		public void ForceDeleteFileWin32_LockedFile_MessageIncludesAttributesAndSize()
		{
			string filePath = Path.Join(_tempDir.FullName, "telemetry.txt");
			File.WriteAllBytes(filePath, new byte[12345]);

			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			try
			{
				using FileStream _ = new(filePath, FileMode.Open, FileAccess.Read, FileShare.None);
				WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(
					() => FileUtils.ForceDeleteFileWin32(filePath));

				Assert.Contains("Attributes: 0x", ex.Message, StringComparison.Ordinal);
				Assert.Contains("Size: 12345", ex.Message, StringComparison.Ordinal);
				Assert.Contains("LastWrite: ", ex.Message, StringComparison.Ordinal);
				Assert.Contains("ReparsePoint: False", ex.Message, StringComparison.Ordinal);
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
			}
		}

		[TestMethod]
		public void ForceDeleteDirectory_LockedFileInside_ThreadsPosixFallbackAndLogger()
		{
			string subDir = Path.Join(_tempDir.FullName, "DirWithLockedFile");
			Directory.CreateDirectory(subDir);
			string filePath = Path.Combine(subDir, "locked_inside.txt");
			File.WriteAllText(filePath, "x");

			FileUtils.s_retryDelaysOverride.Value = [1, 1, 1, 1];
			try
			{
				using FileStream _ = new(filePath, FileMode.Open, FileAccess.Read, FileShare.None);

				CapturingLogger logger = new();
				WrappedFileOrDirectoryException ex = Assert.ThrowsExactly<WrappedFileOrDirectoryException>(
					() => FileUtils.ForceDeleteDirectory(subDir, usePosixFallback: true, logger: logger));

				// usePosixFallback reached ForceDeleteFileWin32 - if the flag was dropped during
				// recursion the throw message would lack this annotation.
				Assert.Contains("POSIX-delete fallback attempted; failed with error", ex.Message, StringComparison.Ordinal);

				// Logger was wired through but never invoked: POSIX-delete also failed
				// (FileShare.None denies the DELETE-access open), so no warning was emitted.
				// An empty Entries here distinguishes "logger threaded but POSIX failed" from
				// "logger was lost during recursion".
				Assert.IsEmpty(logger.Entries);

				// File and directory both remain because no delete path succeeded.
				Assert.IsTrue(File.Exists(filePath));
				Assert.IsTrue(Directory.Exists(subDir));
			}
			finally
			{
				FileUtils.s_retryDelaysOverride.Value = null;
			}
		}

		[TestMethod]
		public void GetFileLockInfoWin32_ReturnsCommandLineAndParentInfo()
		{
			string tempFile = Path.Combine(_tempDir.FullName, "locked_file.txt");
			File.WriteAllText(tempFile, "test content");

			// Create a file and lock it from this process and verify we can detect the lock
			using FileStream lockedStream = new (tempFile, FileMode.Open, FileAccess.Read, FileShare.None);
			List<FileLockInfoWin32> lockInfoList = FileUtils.GetFileLockInfoWin32(tempFile);
			Assert.IsNotEmpty(lockInfoList);

			// Find our process (the current test runner)
			int currentPid = Environment.ProcessId;
			FileLockInfoWin32? ourLock = lockInfoList.Find(l => l.ProcessId == currentPid);
			Assert.IsNotNull(ourLock);

			// Verify command line is present (should contain dotnet or testhost)
			Assert.IsNotNull(ourLock.CommandLine);
			Assert.IsGreaterThan(0, ourLock.CommandLine.Length);

			// Verify parent process info is present
			Assert.IsGreaterThan(0, ourLock.ParentProcessId);

			// Verify ToString() includes all the info in a readable format
			string lockString = ourLock.ToString();
			Assert.IsTrue(lockString.Contains(ourLock.ProcessId.ToString(), StringComparison.Ordinal));
			Assert.IsTrue(lockString.Contains("Command line:", StringComparison.Ordinal));
			Assert.IsTrue(lockString.Contains("Parent:", StringComparison.Ordinal));

			// Check multi-line formatting
			string[] lines = lockString.Split('\n');
			Assert.IsGreaterThanOrEqualTo(2, lines.Length);
		}

		[TestMethod]
		public void GetFileLockInfoWin32_MissingFile_ReturnsEmpty()
		{
			Assert.IsEmpty(FileUtils.GetFileLockInfoWin32(Path.Join(_tempDir.FullName, "missing.txt")));
		}

		[TestMethod]
		public void GetFileLockInfoWin32_ConcurrentQueries_ReportOnlyTheHolder()
		{
			// The child holds a handle to its working directory. Each query also holds a handle while it runs, which a
			// concurrent query in this process would report as this process.
			string dir = Path.Join(_tempDir.FullName, "ChildWorkingDir");
			Directory.CreateDirectory(dir);
			ProcessStartInfo startInfo = new("cmd.exe", "/d /c \"echo ready&set /p unused=\"")
			{
				WorkingDirectory = dir,
				RedirectStandardInput = true,
				RedirectStandardOutput = true,
				UseShellExecute = false,
				CreateNoWindow = true,
			};
			using Process child = Process.Start(startInfo)!;
			try
			{
				Assert.AreEqual("ready", child.StandardOutput.ReadLine());

				const int ThreadCount = 16;
				List<int>[] results = new List<int>[ThreadCount];
				using Barrier barrier = new(ThreadCount);
				Thread[] threads = new Thread[ThreadCount];
				for (int idx = 0; idx < ThreadCount; idx++)
				{
					int threadIdx = idx;
					threads[idx] = new Thread(() =>
					{
						barrier.SignalAndWait();
						results[threadIdx] = FileUtils.GetFileLockInfoWin32(dir).ConvertAll(x => x.ProcessId);
					});
					threads[idx].Start();
				}
				foreach (Thread thread in threads)
				{
					thread.Join();
				}

				foreach (List<int> processIds in results)
				{
					CollectionAssert.Contains(processIds, child.Id);
					CollectionAssert.DoesNotContain(processIds, Environment.ProcessId);
				}
			}
			finally
			{
				child.StandardInput.Close();
				if (!child.WaitForExit(TimeSpan.FromSeconds(10)))
				{
					child.Kill();
				}
			}
		}

		// No BCL API creates an NTFS directory junction. mklink /J needs no privilege (unlike symlinks,
		// which require SeCreateSymbolicLink / Developer Mode), so it is the reliable way to build one in CI.
		static void CreateJunction(string linkDir, string targetDir)
		{
			ProcessStartInfo psi = new("cmd.exe", $"/c mklink /J \"{linkDir}\" \"{targetDir}\"")
			{
				UseShellExecute = false,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				CreateNoWindow = true,
			};
			using Process proc = Process.Start(psi)!;
			string stderr = proc.StandardError.ReadToEnd();
			string stdout = proc.StandardOutput.ReadToEnd();
			proc.WaitForExit();
			Assert.AreEqual(0, proc.ExitCode, $"mklink /J failed: {stderr}{stdout}");
			Assert.IsTrue(File.GetAttributes(linkDir).HasFlag(FileAttributes.ReparsePoint),
				"Expected the created junction to be a reparse point");
		}

		[TestMethod]
		public void ForceDeleteDirectory_JunctionInsideTree_TargetContentsSurvive()
		{
			// The data-loss regression: a per-agent cache exposed to a sandbox via a junction. Deleting the
			// sandbox must unlink the junction, NOT recurse through it and wipe the target's real contents.
			string target = Path.Join(_tempDir.FullName, "CacheTarget");
			Directory.CreateDirectory(target);
			string precious = Path.Join(target, "precious.bin");
			File.WriteAllText(precious, "keep me");

			string sandbox = Path.Join(_tempDir.FullName, "Sandbox");
			Directory.CreateDirectory(sandbox);
			CreateJunction(Path.Join(sandbox, "cache"), target);

			FileUtils.ForceDeleteDirectory(sandbox);

			Assert.IsFalse(Directory.Exists(sandbox), "Sandbox tree should be deleted");
			Assert.IsTrue(Directory.Exists(target), "Junction target directory must survive");
			Assert.IsTrue(File.Exists(precious), "Junction target contents must survive");
		}

		[TestMethod]
		public void ForceDeleteDirectoryContents_JunctionInsideTree_TargetContentsSurvive()
		{
			// Same guarantee on the public ForceDeleteDirectoryContents entry point (keeps the dir itself).
			string target = Path.Join(_tempDir.FullName, "CacheTarget2");
			Directory.CreateDirectory(target);
			string precious = Path.Join(target, "precious.bin");
			File.WriteAllText(precious, "keep me");

			string sandbox = Path.Join(_tempDir.FullName, "Sandbox2");
			Directory.CreateDirectory(sandbox);
			CreateJunction(Path.Join(sandbox, "cache"), target);

			FileUtils.ForceDeleteDirectoryContents(sandbox);

			Assert.IsTrue(Directory.Exists(sandbox), "Directory itself should remain");
			Assert.IsFalse(Directory.Exists(Path.Join(sandbox, "cache")), "Junction should be unlinked");
			Assert.IsTrue(Directory.Exists(target), "Junction target directory must survive");
			Assert.IsTrue(File.Exists(precious), "Junction target contents must survive");
		}

		[TestMethod]
		public void ForceDeleteDirectory_JunctionAsTopLevelTarget_UnlinksOnly()
		{
			// Junction passed DIRECTLY to ForceDeleteDirectory: the top-level reparse guard must unlink the
			// link without recursing into (and emptying) the target.
			string target = Path.Join(_tempDir.FullName, "CacheTarget3");
			Directory.CreateDirectory(target);
			string precious = Path.Join(target, "precious.bin");
			File.WriteAllText(precious, "keep me");

			string junction = Path.Join(_tempDir.FullName, "DirectJunction");
			CreateJunction(junction, target);

			FileUtils.ForceDeleteDirectory(junction);

			Assert.IsFalse(Directory.Exists(junction), "Junction link should be removed");
			Assert.IsTrue(Directory.Exists(target), "Junction target directory must survive");
			Assert.IsTrue(File.Exists(precious), "Junction target contents must survive");
		}

		// Ground-truth capability check: creating a directory symlink needs Developer Mode, elevation, or the
		// SeCreateSymbolicLink privilege. Build agents usually have none, so the symlink test must skip (not
		// fail) there. Probing beats reading the Developer Mode registry flag: it also accounts for elevation
		// and held privilege, and won't wrongly skip on an elevated agent that has Dev Mode off.
		static bool CanCreateDirectorySymlinks()
		{
			string probeTarget = Path.Join(Path.GetTempPath(), "symprobe-tgt-" + Guid.NewGuid().ToString()[..8]);
			string probeLink = Path.Join(Path.GetTempPath(), "symprobe-lnk-" + Guid.NewGuid().ToString()[..8]);
			try
			{
				Directory.CreateDirectory(probeTarget);
				Directory.CreateSymbolicLink(probeLink, probeTarget);
				return true;
			}
			catch
			{
				return false;
			}
			finally
			{
				try
				{ 
					if (Directory.Exists(probeLink)) 
					{ 
						Directory.Delete(probeLink); 
					} 
				} 
				catch 
				{ /* best effort */ }
				try
				{
					if (Directory.Exists(probeTarget)) 
					{
						Directory.Delete(probeTarget);
					}
				}
				catch 
				{ /* best effort */ }
			}
		}

		[TestMethod]
		public void ForceDeleteDirectory_DirectorySymlinkInsideTree_TargetContentsSurvive()
		{
			// The other name-surrogate kind (IO_REPARSE_TAG_SYMLINK). Skips (does not fail) when the machine
			// cannot create directory symlinks - e.g. a build agent without Developer Mode/elevation/privilege.
			if (!CanCreateDirectorySymlinks())
			{
				Assert.Inconclusive("Skipped: this machine cannot create directory symlinks (Developer Mode off / no privilege).");
			}

			string target = Path.Join(_tempDir.FullName, "SymTarget");
			Directory.CreateDirectory(target);
			string precious = Path.Join(target, "precious.bin");
			File.WriteAllText(precious, "keep me");

			string sandbox = Path.Join(_tempDir.FullName, "SymSandbox");
			Directory.CreateDirectory(sandbox);
			Directory.CreateSymbolicLink(Path.Join(sandbox, "link"), target);

			FileUtils.ForceDeleteDirectory(sandbox);

			Assert.IsFalse(Directory.Exists(sandbox), "Sandbox tree should be deleted");
			Assert.IsTrue(Directory.Exists(target), "Symlink target directory must survive");
			Assert.IsTrue(File.Exists(precious), "Symlink target contents must survive");
		}
	}
}
