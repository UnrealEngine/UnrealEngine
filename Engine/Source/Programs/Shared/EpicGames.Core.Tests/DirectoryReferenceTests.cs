// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.Core.Tests;

[TestClass]
public class DirectoryReferenceTests
{
	[TestCleanup]
	public void RemoveTempDir()
	{
		if (Directory.Exists(_tempDir.FullName))
		{
			foreach (string file in Directory.EnumerateFiles(_tempDir.FullName, "*", SearchOption.AllDirectories))
			{
				File.SetAttributes(file, FileAttributes.Normal);
			}
			Directory.Delete(_tempDir.FullName, true);
		}
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	[DataRow(@"C:\a\b", new[] { "../c" }, @"C:\a\c")]
	[DataRow(@"C:\a", new[] { "../../x" }, @"C:\x")]
	[DataRow(@"C:\a", new[] { ".." }, @"C:\")]
	[DataRow(@"C:\a\b", new[] { "../.." }, @"C:\")]
	[DataRow(@"C:\", new[] { ".." }, @"C:\")]
	[DataRow(@"C:\a", new[] { "..", "..", "x" }, @"C:\x")]
	[DataRow(@"\\server\share\a", new[] { "../../x" }, @"\\server\share\x")]
	[DataRow(@"\\server\share\a", new[] { "..", ".." }, @"\\server\share")]
	[DataRow(@"C:\x", new[] { @"D:\a", "..", ".." }, @"D:\")]
	public void Combine_ParentOfWindowsRoot_StopsAtRoot(string baseDirectory, string[] fragments, string expected)
		=> Assert.AreEqual(expected, DirectoryReference.Combine(new DirectoryReference(baseDirectory), fragments).FullName);

	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	[DataRow("/tmp/a/b", new[] { "../c" }, "/tmp/a/c")]
	[DataRow("/tmp/a", new[] { "../../../x" }, "/x")]
	[DataRow("/tmp", new[] { ".." }, "/")]
	[DataRow("/tmp/a", new[] { "../.." }, "/")]
	[DataRow("/", new[] { ".." }, "/")]
	[DataRow("/", new[] { "../x" }, "/x")]
	[DataRow("/tmp", new[] { "..", "x" }, "/x")]
	[DataRow("/x", new[] { "/tmp", "..", ".." }, "/")]
	public void Combine_ParentOfUnixRoot_StopsAtRoot(string baseDirectory, string[] fragments, string expected)
		=> Assert.AreEqual(expected, DirectoryReference.Combine(new DirectoryReference(baseDirectory), fragments).FullName);

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	[DataRow(@"D:\a\", @"D:\a")]
	[DataRow(@"D:\", @"D:\")]
	[DataRow(@"\\server\share\a\", @"\\server\share\a")]
	public void Combine_WindowsAbsoluteFragmentWithTrailingSeparator_RemovesSeparatorUnlessRoot(string fragment, string expected)
		=> Assert.AreEqual(expected, DirectoryReference.Combine(new DirectoryReference(@"C:\x"), fragment).FullName);

	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	[DataRow("/tmp/", "/tmp")]
	[DataRow("/tmp//", "/tmp")]
	[DataRow("/", "/")]
	public void Combine_UnixAbsoluteFragmentWithTrailingSeparator_RemovesSeparatorUnlessRoot(string fragment, string expected)
		=> Assert.AreEqual(expected, DirectoryReference.Combine(new DirectoryReference("/x"), fragment).FullName);

	[TestMethod]
	public void Copy_NestedTree_CopiesEveryFile()
	{
		DirectoryReference source = DirectoryReference.Combine(_tempDir, "Source");
		CreateFile(FileReference.Combine(source, "a.txt"), "a");
		CreateFile(FileReference.Combine(source, "Sub", "b.txt"), "b");
		CreateFile(FileReference.Combine(source, "Sub", "Deeper", "c.txt"), "c");
		DirectoryReference target = DirectoryReference.Combine(_tempDir, "Target");

		DirectoryReference.Copy(source, target);

		string[] copied = [.. DirectoryReference.EnumerateFiles(target, "*", SearchOption.AllDirectories).Select(x => x.MakeRelativeTo(target)).Order(StringComparer.Ordinal)];
		string[] expected = [Path.Join("Sub", "Deeper", "c.txt"), Path.Join("Sub", "b.txt"), "a.txt"];
		CollectionAssert.AreEqual(expected.Order(StringComparer.Ordinal).ToArray(), copied);
		Assert.AreEqual("c", FileReference.ReadAllText(FileReference.Combine(target, "Sub", "Deeper", "c.txt")));
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void Copy_LockedFile_NamesThisProcess()
	{
		DirectoryReference source = DirectoryReference.Combine(_tempDir, "Source");
		FileReference lockedFile = FileReference.Combine(source, "locked.txt");
		CreateFile(lockedFile, "x");
		using FileStream lockedStream = new(lockedFile.FullName, FileMode.Open, FileAccess.Read, FileShare.None);

		IOException ex = Assert.ThrowsExactly<IOException>(() => DirectoryReference.Copy(source, DirectoryReference.Combine(_tempDir, "Target")));

		AssertNamesThisProcess(lockedFile.FullName, ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void Delete_OpenDirectoryHandle_NamesThisProcess()
	{
		DirectoryReference dir = CreateDirectory("HandleDir");
		using SafeFileHandle handle = HoldDirectoryHandle(dir.FullName);

		IOException ex = Assert.ThrowsExactly<IOException>(() => DirectoryReference.Delete(dir));

		AssertNamesThisProcess(dir.FullName, ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void DeleteNotRecursive_OpenDirectoryHandle_NamesThisProcess()
	{
		DirectoryReference dir = CreateDirectory("HandleDir");
		using SafeFileHandle handle = HoldDirectoryHandle(dir.FullName);

		IOException ex = Assert.ThrowsExactly<IOException>(() => DirectoryReference.Delete(dir, false));

		AssertNamesThisProcess(dir.FullName, ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void DeleteRecursive_LockedFileInside_NamesFile()
	{
		DirectoryReference dir = CreateDirectory("Tree");
		CreateFile(FileReference.Combine(dir, "unlocked.txt"), "x");
		FileReference lockedFile = FileReference.Combine(dir, "Sub", "locked.txt");
		CreateFile(lockedFile, "x");
		using FileStream lockedStream = new(lockedFile.FullName, FileMode.Open, FileAccess.Read, FileShare.None);

		IOException ex = Assert.ThrowsExactly<IOException>(() => DirectoryReference.Delete(dir, true));

		// The directory itself isn't reported, even though the delete holds a search handle on it while it runs
		AssertNamesThisProcess(lockedFile.FullName, ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void DeleteRecursive_ReadOnlyFileInside_NoneDetected()
	{
		DirectoryReference dir = CreateDirectory("Tree");
		FileReference readOnlyFile = FileReference.Combine(dir, "Sub", "readonly.txt");
		CreateFile(readOnlyFile, "x");
		FileReference.SetAttributes(readOnlyFile, FileAttributes.ReadOnly);

		UnauthorizedAccessException ex = Assert.ThrowsExactly<UnauthorizedAccessException>(() => DirectoryReference.Delete(dir, true));

		Assert.AreEqual($"Processes with open handles to {dir.FullName} or its contents: none detected", ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void Move_OpenDirectoryHandle_NamesThisProcess()
	{
		DirectoryReference dir = CreateDirectory("HandleDir");
		using SafeFileHandle handle = HoldDirectoryHandle(dir.FullName);

		IOException ex = Assert.ThrowsExactly<IOException>(() => DirectoryReference.Move(dir, DirectoryReference.Combine(_tempDir, "Moved")));

		AssertNamesThisProcess(dir.FullName, ExceptionUtils.GetContext(ex).Single());
	}

	private readonly DirectoryReference _tempDir = FileUtilsTest.CreateTempDir();

	[DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
	private static extern SafeFileHandle CreateFileW(string lpFileName, uint dwDesiredAccess, uint dwShareMode, IntPtr lpSecurityAttributes, uint dwCreationDisposition, uint dwFlagsAndAttributes, IntPtr hTemplateFile);

	private DirectoryReference CreateDirectory(string name)
	{
		DirectoryReference dir = DirectoryReference.Combine(_tempDir, name);
		DirectoryReference.CreateDirectory(dir);
		return dir;
	}

	private static void CreateFile(FileReference file, string contents)
	{
		DirectoryReference.CreateDirectory(file.Directory);
		File.WriteAllText(file.FullName, contents);
	}

	private static SafeFileHandle HoldDirectoryHandle(string path)
	{
		SafeFileHandle handle = CreateFileW(path, 0x80000000 /* GENERIC_READ */, 0x01 /* FILE_SHARE_READ */, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0x02000000 /* FILE_FLAG_BACKUP_SEMANTICS */, IntPtr.Zero);
		Assert.IsFalse(handle.IsInvalid, $"Failed to open directory handle on {path}");
		return handle;
	}

	private static void AssertNamesThisProcess(string path, string context)
	{
		Assert.StartsWith($"Processes with open handles to {path}:\n", context, StringComparison.Ordinal);
		Assert.Contains($"{Environment.ProcessId} (this process): ", context, StringComparison.Ordinal);
	}
}
