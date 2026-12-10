// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
public class FileReferenceTests
{
	public static IEnumerable<object[]> SingleFileOperationNames => s_singleFileOperations.Keys.Select(x => new object[] { x });

	public static IEnumerable<object[]> TwoFileOperationNames => s_twoFileOperations.Keys.Select(x => new object[] { x });

	[TestCleanup]
	public void RemoveTempDir()
	{
		if (Directory.Exists(_tempDir.FullName))
		{
			Directory.Delete(_tempDir.FullName, true);
		}
	}

	[TestMethod]
	[DynamicData(nameof(SingleFileOperationNames))]
	public async Task SingleFileOperation_UnlockedFile_SucceedsAsync(string operation)
	{
		FileReference file = CreateFile("file.txt");

		await s_singleFileOperations[operation](file);
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	[DynamicData(nameof(SingleFileOperationNames))]
	public async Task SingleFileOperation_LockedFile_NamesThisProcessAsync(string operation)
	{
		FileReference file = CreateFile("locked.txt");
		using FileStream lockedStream = LockFile(file);

		IOException ex = await Assert.ThrowsAsync<IOException>(() => s_singleFileOperations[operation](file));

		Assert.AreEqual(SharingViolationHResult, ex.HResult);
		AssertNamesThisProcess(file, ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	[DynamicData(nameof(TwoFileOperationNames))]
	public async Task TwoFileOperation_NewTarget_SucceedsAsync(string operation)
	{
		FileReference source = CreateFile("source.txt");
		FileReference target = FileReference.Combine(_tempDir, "target.txt");

		await s_twoFileOperations[operation](source, target);

		Assert.IsTrue(FileReference.Exists(target));
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	[DynamicData(nameof(TwoFileOperationNames))]
	public async Task TwoFileOperation_LockedSource_DescribesSourceAsync(string operation)
	{
		FileReference source = CreateFile("source.txt");
		FileReference target = FileReference.Combine(_tempDir, "target.txt");
		using FileStream lockedStream = LockFile(source);

		IOException ex = await Assert.ThrowsAsync<IOException>(() => s_twoFileOperations[operation](source, target));

		// The target doesn't exist, so there's nothing to describe for it
		AssertNamesThisProcess(source, ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	[DataRow("Copy(overwrite)")]
	[DataRow("Move(overwrite)")]
	public async Task TwoFileOperation_LockedTarget_DescribesBothPathsAsync(string operation)
	{
		FileReference source = CreateFile("source.txt");
		FileReference target = CreateFile("target.txt");
		using FileStream lockedStream = LockFile(target);

		Exception ex = await Assert.ThrowsAsync<Exception>(() => s_twoFileOperations[operation](source, target));

		string[] context = [.. ExceptionUtils.GetContext(ex)];
		Assert.HasCount(2, context);
		Assert.AreEqual($"Processes with open handles to {source.FullName}: none detected", context[0]);
		AssertNamesThisProcess(target, context[1]);
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void WriteAllText_ReadOnlyFile_NoneDetected()
	{
		FileReference file = CreateFile("readonly.txt");
		FileReference.SetAttributes(file, FileAttributes.ReadOnly);
		try
		{
			UnauthorizedAccessException ex = Assert.ThrowsExactly<UnauthorizedAccessException>(() => FileReference.WriteAllText(file, "y"));
			Assert.AreEqual($"Processes with open handles to {file.FullName}: none detected", ExceptionUtils.GetContext(ex).Single());
		}
		finally
		{
			FileReference.SetAttributes(file, FileAttributes.Normal);
		}
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void Open_TruncateMappedFile_NamesThisProcess()
	{
		FileReference file = CreateFile("mapped.txt");
		using FileStream stream = new(file.FullName, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite);
		using MemoryMappedFile mapping = MemoryMappedFile.CreateFromFile(stream, null, 0, MemoryMappedFileAccess.ReadWrite, HandleInheritability.None, leaveOpen: true);
		using MemoryMappedViewAccessor view = mapping.CreateViewAccessor();

		IOException ex = Assert.ThrowsExactly<IOException>(() => FileReference.Open(file, FileMode.Create, FileAccess.Write, FileShare.ReadWrite));

		Assert.AreEqual(unchecked((int)0x800704C8), ex.HResult, "Expected ERROR_USER_MAPPED_FILE");
		AssertNamesThisProcess(file, ExceptionUtils.GetContext(ex).Single());
	}

	[TestMethod]
	public void ReadAllBytes_MissingFile_NoContext()
	{
		FileReference file = FileReference.Combine(_tempDir, "missing.txt");

		FileNotFoundException ex = Assert.ThrowsExactly<FileNotFoundException>(() => FileReference.ReadAllBytes(file));

		Assert.IsEmpty(ExceptionUtils.GetContext(ex));
	}

	[TestMethod]
	public void GetEncoding_Utf16File_DetectsEncoding()
	{
		FileReference file = FileReference.Combine(_tempDir, "utf16.txt");
		File.WriteAllText(file.FullName, "text", Encoding.Unicode);

		Encoding encoding = FileReference.GetEncoding(file, out int skipBytes);

		Assert.AreEqual(Encoding.Unicode, encoding);
		Assert.AreEqual(2, skipBytes);
	}

	[TestMethod]
	public async Task GetEncodingAsync_Utf16File_DetectsEncodingAsync()
	{
		FileReference file = FileReference.Combine(_tempDir, "utf16.txt");
		await File.WriteAllTextAsync(file.FullName, "text", Encoding.Unicode);

		Assert.AreEqual(Encoding.Unicode, await FileReference.GetEncodingAsync(file));
	}

	[TestMethod]
	[OSCondition(OperatingSystems.Windows)]
	public void GetEncoding_LockedFile_ReturnsDefault()
	{
		FileReference file = FileReference.Combine(_tempDir, "utf16.txt");
		File.WriteAllText(file.FullName, "text", Encoding.Unicode);
		using FileStream lockedStream = LockFile(file);

		Encoding encoding = FileReference.GetEncoding(file, out int skipBytes);

		Assert.AreEqual(Encoding.Default, encoding);
		Assert.AreEqual(0, skipBytes);
	}

	[TestMethod]
	public void Combine_ParentOfRoot_StopsAtRoot()
	{
		DirectoryReference root = _tempDir;
		while (root.ParentDirectory is DirectoryReference parent)
		{
			root = parent;
		}
		string pastRoot = String.Join('/', Enumerable.Repeat("..", _tempDir.FullName.Count(x => x == Path.DirectorySeparatorChar) + 1));

		FileReference file = FileReference.Combine(_tempDir, pastRoot, "file.txt");

		Assert.AreEqual(Path.Join(root.FullName, "file.txt"), file.FullName);
	}

	private const int SharingViolationHResult = unchecked((int)0x80070020);

	private static readonly byte[] s_bytes = Encoding.UTF8.GetBytes("y\n");
	private static readonly string[] s_lines = ["y"];

	// Every FileReference method that opens, replaces or deletes a single file
	private static readonly Dictionary<string, Func<FileReference, Task>> s_singleFileOperations = new()
	{
		["Open(mode)"] = file => Run(() => FileReference.Open(file, FileMode.Open).Dispose()),
		["Open(mode, access)"] = file => Run(() => FileReference.Open(file, FileMode.Open, FileAccess.Read).Dispose()),
		["Open(mode, access, share)"] = file => Run(() => FileReference.Open(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite).Dispose()),
		["ReadAllBytes"] = file => Run(() => FileReference.ReadAllBytes(file)),
		["ReadAllText"] = file => Run(() => FileReference.ReadAllText(file)),
		["ReadAllText(encoding)"] = file => Run(() => FileReference.ReadAllText(file, Encoding.UTF8)),
		["ReadAllLines"] = file => Run(() => FileReference.ReadAllLines(file)),
		["ReadAllLines(encoding)"] = file => Run(() => FileReference.ReadAllLines(file, Encoding.UTF8)),
		["WriteAllBytes(array)"] = file => Run(() => FileReference.WriteAllBytes(file, s_bytes)),
		["WriteAllBytes(span)"] = file => Run(() => FileReference.WriteAllBytes(file, new ReadOnlySpan<byte>(s_bytes))),
		["WriteAllLines(enumerable)"] = file => Run(() => FileReference.WriteAllLines(file, s_lines.AsEnumerable())),
		["WriteAllLines(enumerable, encoding)"] = file => Run(() => FileReference.WriteAllLines(file, s_lines.AsEnumerable(), Encoding.UTF8)),
		["WriteAllLines(array)"] = file => Run(() => FileReference.WriteAllLines(file, s_lines)),
		["WriteAllLines(array, encoding)"] = file => Run(() => FileReference.WriteAllLines(file, s_lines, Encoding.UTF8)),
		["WriteAllText"] = file => Run(() => FileReference.WriteAllText(file, "y")),
		["WriteAllText(encoding)"] = file => Run(() => FileReference.WriteAllText(file, "y", Encoding.UTF8)),
		["AppendAllLines(enumerable)"] = file => Run(() => FileReference.AppendAllLines(file, s_lines.AsEnumerable())),
		["AppendAllLines(enumerable, encoding)"] = file => Run(() => FileReference.AppendAllLines(file, s_lines.AsEnumerable(), Encoding.UTF8)),
		["AppendAllLines(array)"] = file => Run(() => FileReference.AppendAllLines(file, s_lines)),
		["AppendAllLines(array, encoding)"] = file => Run(() => FileReference.AppendAllLines(file, s_lines, Encoding.UTF8)),
		["AppendAllText"] = file => Run(() => FileReference.AppendAllText(file, "y")),
		["AppendAllText(encoding)"] = file => Run(() => FileReference.AppendAllText(file, "y", Encoding.UTF8)),
		["Delete"] = file => Run(() => FileReference.Delete(file)),
		["ReadAllBytesAsync"] = file => FileReference.ReadAllBytesAsync(file),
		["ReadAllTextAsync"] = file => FileReference.ReadAllTextAsync(file),
		["ReadAllTextAsync(encoding)"] = file => FileReference.ReadAllTextAsync(file, Encoding.UTF8),
		["ReadAllLinesAsync"] = file => FileReference.ReadAllLinesAsync(file),
		["ReadAllLinesAsync(encoding)"] = file => FileReference.ReadAllLinesAsync(file, Encoding.UTF8),
		["WriteAllBytesAsync(array)"] = file => FileReference.WriteAllBytesAsync(file, s_bytes),
		["WriteAllBytesAsync(memory)"] = file => FileReference.WriteAllBytesAsync(file, new ReadOnlyMemory<byte>(s_bytes)),
		["WriteAllLinesAsync(enumerable)"] = file => FileReference.WriteAllLinesAsync(file, s_lines.AsEnumerable()),
		["WriteAllLinesAsync(enumerable, encoding)"] = file => FileReference.WriteAllLinesAsync(file, s_lines.AsEnumerable(), Encoding.UTF8),
		["WriteAllLinesAsync(array)"] = file => FileReference.WriteAllLinesAsync(file, s_lines),
		["WriteAllLinesAsync(array, encoding)"] = file => FileReference.WriteAllLinesAsync(file, s_lines, Encoding.UTF8),
		["WriteAllTextAsync"] = file => FileReference.WriteAllTextAsync(file, "y"),
		["WriteAllTextAsync(encoding)"] = file => FileReference.WriteAllTextAsync(file, "y", Encoding.UTF8),
		["AppendAllLinesAsync(enumerable)"] = file => FileReference.AppendAllLinesAsync(file, s_lines.AsEnumerable()),
		["AppendAllLinesAsync(enumerable, encoding)"] = file => FileReference.AppendAllLinesAsync(file, s_lines.AsEnumerable(), Encoding.UTF8),
		["AppendAllLinesAsync(array)"] = file => FileReference.AppendAllLinesAsync(file, s_lines),
		["AppendAllLinesAsync(array, encoding)"] = file => FileReference.AppendAllLinesAsync(file, s_lines, Encoding.UTF8),
		["AppendAllTextAsync"] = file => FileReference.AppendAllTextAsync(file, "y"),
		["AppendAllTextAsync(encoding)"] = file => FileReference.AppendAllTextAsync(file, "y", Encoding.UTF8),
	};

	// Every FileReference method that copies or moves a file
	private static readonly Dictionary<string, Func<FileReference, FileReference, Task>> s_twoFileOperations = new()
	{
		["Copy"] = (source, target) => Run(() => FileReference.Copy(source, target)),
		["Copy(overwrite)"] = (source, target) => Run(() => FileReference.Copy(source, target, true)),
		["Move"] = (source, target) => Run(() => FileReference.Move(source, target)),
		["Move(overwrite)"] = (source, target) => Run(() => FileReference.Move(source, target, true)),
	};

	private readonly DirectoryReference _tempDir = FileUtilsTest.CreateTempDir();

	private FileReference CreateFile(string name)
	{
		FileReference file = FileReference.Combine(_tempDir, name);
		File.WriteAllText(file.FullName, "x\n");
		return file;
	}

	private static FileStream LockFile(FileReference file) => new(file.FullName, FileMode.Open, FileAccess.Read, FileShare.None);

	private static void AssertNamesThisProcess(FileReference file, string context)
	{
		Assert.StartsWith($"Processes with open handles to {file.FullName}:\n", context, StringComparison.Ordinal);
		Assert.Contains($"{Environment.ProcessId} (this process): ", context, StringComparison.Ordinal);
	}

	private static Task Run(Action action)
	{
		action();
		return Task.CompletedTask;
	}
}
