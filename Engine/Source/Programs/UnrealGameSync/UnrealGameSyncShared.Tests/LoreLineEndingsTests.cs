// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using EpicGames.Core;
using UnrealGameSync.Lore;
using Xunit;

namespace UnrealGameSync.Tests
{
	public class LoreLineEndingsTests
	{
		static byte[] Ascii(string text) => Encoding.ASCII.GetBytes(text);

		static byte[] Utf16(string text) => new byte[] { 0xFF, 0xFE }.Concat(Encoding.Unicode.GetBytes(text)).ToArray();

		[Fact]
		public void BinaryFilesAreRecognisedWithoutReadingThem()
		{
			string dir = Path.Combine(Path.GetTempPath(), $"ugs-lore-mightbetext-{Guid.NewGuid():N}");
			Directory.CreateDirectory(dir);
			try
			{
				// Text, plain and UTF-16 (with its byte order mark, whose code units contain NUL bytes)
				string text = Path.Combine(dir, "Test.h");
				File.WriteAllBytes(text, Ascii("// a\r\n// b\r\n"));
				Assert.True(LoreLineEndings.MightBeText(new FileInfo(text)));
				string utf16 = Path.Combine(dir, "Utf16.archive");
				File.WriteAllBytes(utf16, Utf16("a\r\nb\r\n"));
				Assert.True(LoreLineEndings.MightBeText(new FileInfo(utf16)));

				// A known binary type isn't opened, whatever it holds
				string asset = Path.Combine(dir, "Test.uasset");
				File.WriteAllBytes(asset, Ascii("text-looking\r\n"));
				Assert.False(LoreLineEndings.MightBeText(new FileInfo(asset)));

				// A NUL in the first bytes means binary content, and the file isn't converted
				string binary = Path.Combine(dir, "Test.dat");
				File.WriteAllBytes(binary, Ascii("a\r\n").Concat(new byte[] { 0, 1, 2 }).ToArray());
				Assert.False(LoreLineEndings.MightBeText(new FileInfo(binary)));
				Assert.False(LoreLineEndings.ConvertFile(new EpicGames.Core.FileReference(binary), LoreLineEndings.TryConvertCrlfToLf));
				Assert.Equal(Ascii("a\r\n").Concat(new byte[] { 0, 1, 2 }).ToArray(), File.ReadAllBytes(binary));

				// Binary content without a NUL byte (a small blob) isn't text either: it has too many control characters, so its CRLF bytes
				// aren't converted
				string blob = Path.Combine(dir, "Blob.bin");
				byte[] blobBytes = Enumerable.Range(1, 255).Select(x => (byte)x).Concat(Ascii("\r\n")).ToArray();
				File.WriteAllBytes(blob, blobBytes);
				Assert.False(LoreLineEndings.MightBeText(new FileInfo(blob)));
				Assert.False(LoreLineEndings.ConvertFile(new EpicGames.Core.FileReference(blob), LoreLineEndings.TryConvertCrlfToLf));
				Assert.Equal(blobBytes, File.ReadAllBytes(blob));

				// Extensions text formats share with binary ones are told apart by content: a Wavefront mesh is text
				string mesh = Path.Combine(dir, "Mesh.obj");
				File.WriteAllBytes(mesh, Ascii("v 0 0 0\r\nv 1 0 0\r\n"));
				Assert.True(LoreLineEndings.MightBeText(new FileInfo(mesh)));

				// Empty files have nothing to convert
				string empty = Path.Combine(dir, "Empty.txt");
				File.WriteAllBytes(empty, Array.Empty<byte>());
				Assert.False(LoreLineEndings.MightBeText(new FileInfo(empty)));
				Assert.False(LoreLineEndings.MightBeText(new FileInfo(Path.Combine(dir, "Missing.txt"))));
			}
			finally
			{
				Directory.Delete(dir, true);
			}
		}

		[Fact]
		public void LargeTextFilesAreConvertedToo()
		{
			string dir = Path.Combine(Path.GetTempPath(), $"ugs-lore-largetext-{Guid.NewGuid():N}");
			Directory.CreateDirectory(dir);
			try
			{
				// A text file over LargeFileSize (converted one at a time, after the others) and a small one, with their timestamps kept
				string large = Path.Combine(dir, "Large.json");
				byte[] line = Ascii("{ \"key\": \"value\" },\r\n");
				using (FileStream stream = File.Create(large))
				{
					for (long written = 0; written <= LoreLineEndings.LargeFileSize; written += line.Length)
					{
						stream.Write(line, 0, line.Length);
					}
				}
				string small = Path.Combine(dir, "Small.txt");
				File.WriteAllBytes(small, Ascii("a\r\nb\r\n"));
				DateTime stamp = new DateTime(2026, 1, 2, 3, 4, 5, DateTimeKind.Utc);
				File.SetLastWriteTimeUtc(large, stamp);
				File.SetLastWriteTimeUtc(small, stamp);

				List<string> converted = LoreLineEndings.ConvertFiles(new[] { large, small }, LoreLineEndings.TryConvertCrlfToLf, "Converting", null, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, System.Threading.CancellationToken.None);
				Assert.Equal(new[] { large, small }.OrderBy(x => x), converted.OrderBy(x => x));
				Assert.DoesNotContain((byte)'\r', File.ReadAllBytes(large));
				Assert.Equal(Ascii("a\nb\n"), File.ReadAllBytes(small));
				Assert.Equal(stamp, File.GetLastWriteTimeUtc(large));
			}
			finally
			{
				Directory.Delete(dir, true);
			}
		}

		[Fact]
		public void TextStoredWithCrlfGoesBackAsPerforceWritesIt()
		{
			// Depot text with CRLF line endings: Perforce writes CR CR LF, the takeover's conversion gives the depot's CR LF back, and switching
			// back puts CR CR LF back (every LF gets a CR), where the usual conversion leaves files with CR alone
			byte[] perforce = Ascii("a\r\r\nb\r\n");
			byte[]? lore = LoreLineEndings.TryConvertCrlfToLf(perforce);
			Assert.Equal(Ascii("a\r\nb\n"), lore);
			Assert.Null(LoreLineEndings.TryConvertLfToCrlf(lore!));
			Assert.Equal(perforce, LoreLineEndings.TryConvertEveryLfToCrlf(lore!));
			Assert.Null(LoreLineEndings.TryConvertEveryLfToCrlf(Ascii("a\r\nb\0\n")));
			Assert.Null(LoreLineEndings.TryConvertEveryLfToCrlf(Ascii("no line ending")));

			Assert.True(LorePerforceSync.IsTextType("text"));
			Assert.True(LorePerforceSync.IsTextType("text+x"));
			Assert.True(LorePerforceSync.IsTextType("ktext"));
			Assert.True(LorePerforceSync.IsTextType("utf8+w"));
			Assert.True(LorePerforceSync.IsTextType("unicode"));
			Assert.False(LorePerforceSync.IsTextType("binary"));
			Assert.False(LorePerforceSync.IsTextType("binary+l"));
			Assert.False(LorePerforceSync.IsTextType("utf16"));
			Assert.False(LorePerforceSync.IsTextType(null));
		}

		[Fact]
		public void AnInterruptedRestoreRunAgainDoesNotConvertFilesTwice()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-restore-twice-{Guid.NewGuid():N}"));
			ProjectInfo project = new ProjectInfo(root, "test_client", "", "/Project/Project.uproject", FileReference.Combine(root, "Project", "Project.uproject").FullName, "//Depot/Branch", "//Depot/Branch/Project/Project.uproject", false);
			try
			{
				// A is text Lore wrote with LF, B is text the depot stores with CRLF (Lore has it with CR LF)
				DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Scripts"));
				string a = FileReference.Combine(root, "Scripts", "A.py").FullName;
				string b = FileReference.Combine(root, "Scripts", "B.xml").FullName;
				File.WriteAllBytes(a, Ascii("a\nb\n"));
				File.WriteAllBytes(b, Ascii("x\r\ny\r\n"));
				Microsoft.Extensions.Logging.ILogger logger = Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance;

				// First run: the first pass converts A (B has CR, so it's left), and what it left with CRLF is the plan for the second pass
				Assert.False(LoreLineEndings.BeginRestore(project));
				List<string> converted = LoreLineEndings.ConvertFiles(new[] { a, b }, LoreLineEndings.TryConvertLfToCrlf, "test", null, logger, System.Threading.CancellationToken.None);
				Assert.Equal(new[] { a }, converted);
				Assert.Equal(new[] { "Scripts/B.xml" }, LoreLineEndings.GetStoredCrlfPlan(project, new[] { a, b }, new HashSet<string>(converted), false, logger));

				// Killed in the second pass and run again: A has CRLF now too, but the plan is read back, so A is still not taken for
				// depot-stored CRLF text
				Assert.False(LoreLineEndings.BeginRestore(project));
				Assert.Empty(LoreLineEndings.ConvertFiles(new[] { a, b }, LoreLineEndings.TryConvertLfToCrlf, "test", null, logger, System.Threading.CancellationToken.None));
				Assert.Equal(Ascii("a\r\nb\r\n"), File.ReadAllBytes(a));
				Assert.Equal(new[] { "Scripts/B.xml" }, LoreLineEndings.GetStoredCrlfPlan(project, new[] { a, b }, new HashSet<string>(), false, logger));

				// B goes to CR CR LF once; a second run leaves it as it is, rather than adding a third CR
				byte[]? once = LoreLineEndings.TryConvertEveryLfToCrlfOnce(File.ReadAllBytes(b));
				Assert.Equal(Ascii("x\r\r\ny\r\r\n"), once);
				Assert.Null(LoreLineEndings.TryConvertEveryLfToCrlfOnce(once!));
				Assert.Null(LoreLineEndings.TryConvertEveryLfToCrlfOnce(Ascii("no line ending")));

				// Mixed line endings (CRLF and LF, as the mirror has them): the first run adds a CR to every line ending, and a second one,
				// finding a CR CR LF, leaves the file as it is rather than adding a CR to each again
				byte[]? mixed = LoreLineEndings.TryConvertEveryLfToCrlfOnce(Ascii("a\r\nb\n"));
				Assert.Equal(Ascii("a\r\r\nb\r\n"), mixed);
				Assert.Null(LoreLineEndings.TryConvertEveryLfToCrlfOnce(mixed!));
			}
			finally
			{
				if (DirectoryReference.Exists(root))
				{
					ClearReadOnly(root.FullName);
					Directory.Delete(root.FullName, true);
				}
			}
		}

		[Fact]
		public void ARestoreKilledInItsFirstPassLeavesDepotStoredCrlfTextAsItIs()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-restore-killed-{Guid.NewGuid():N}"));
			ProjectInfo project = new ProjectInfo(root, "test_client", "", "/Project/Project.uproject", FileReference.Combine(root, "Project", "Project.uproject").FullName, "//Depot/Branch", "//Depot/Branch/Project/Project.uproject", false);
			try
			{
				// The first run is killed while converting: nothing says which of the files with CRLF it converted. The second run can't tell
				// them from the depot-stored ones, so it plans none (the others stay as they are, rather than get a second CR)
				Microsoft.Extensions.Logging.ILogger logger = Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance;
				string converted = FileReference.Combine(root, "Scripts", "Converted.py").FullName;
				DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Scripts"));
				File.WriteAllBytes(converted, Ascii("a\r\nb\r\n"));
				Assert.False(LoreLineEndings.BeginRestore(project));
				Assert.True(LoreLineEndings.BeginRestore(project));
				Assert.Empty(LoreLineEndings.GetStoredCrlfPlan(project, new[] { converted }, new HashSet<string>(), true, logger));

				// And it stays planned so if the second run is killed too, the third doesn't plan them either
				Assert.False(LoreLineEndings.BeginRestore(project));
				Assert.Empty(LoreLineEndings.GetStoredCrlfPlan(project, new[] { converted }, new HashSet<string>(), false, logger));
			}
			finally
			{
				if (DirectoryReference.Exists(root))
				{
					ClearReadOnly(root.FullName);
					Directory.Delete(root.FullName, true);
				}
			}
		}

		[Fact]
		public void AlwaysWritableFilesAreConvertedAndRecorded()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-plusw-{Guid.NewGuid():N}"));
			ProjectInfo project = new ProjectInfo(root, "test_client", "", "/Project/Project.uproject", FileReference.Combine(root, "Project", "Project.uproject").FullName, "//Depot/Branch", "//Depot/Branch/Project/Project.uproject", false);
			try
			{
				// Writable text files (as Perforce leaves +w files) are converted with their timestamps kept, and recorded on their own;
				// batch files keep CRLF
				DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Localization"));
				string po = FileReference.Combine(root, "Localization", "Category.po").FullName;
				string bat = FileReference.Combine(root, "Localization", "Tool.bat").FullName;
				File.WriteAllBytes(po, Ascii("a\r\nb\r\n"));
				File.WriteAllBytes(bat, Ascii("a\r\nb\r\n"));
				DateTime stamp = new DateTime(2026, 1, 2, 3, 4, 5, DateTimeKind.Utc);
				File.SetLastWriteTimeUtc(po, stamp);

				List<string> converted = LoreLineEndings.ConvertAlwaysWritableToLf(project, new[] { po, bat }, null, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, System.Threading.CancellationToken.None);
				Assert.Equal(new[] { po }, converted);
				Assert.Equal(Ascii("a\nb\n"), File.ReadAllBytes(po));
				Assert.Equal(Ascii("a\r\nb\r\n"), File.ReadAllBytes(bat));
				Assert.Equal(stamp, File.GetLastWriteTimeUtc(po));
				Assert.Equal(0, (int)(File.GetAttributes(po) & FileAttributes.ReadOnly));
				Assert.Equal(new[] { "Localization/Category.po" }, LoreLineEndings.ReadConvertedAlwaysWritable(project));
				Assert.Empty(LoreLineEndings.ReadConverted(project));
			}
			finally
			{
				if (DirectoryReference.Exists(root))
				{
					Directory.Delete(root.FullName, true);
				}
			}
		}

		[Fact]
		public void ARestoreKilledInItsFirstPassStillConvertsTheDepotStoredCrlfTextTheTakeoverRecorded()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-restore-stored-{Guid.NewGuid():N}"));
			ProjectInfo project = new ProjectInfo(root, "test_client", "", "/Project/Project.uproject", FileReference.Combine(root, "Project", "Project.uproject").FullName, "//Depot/Branch", "//Depot/Branch/Project/Project.uproject", false);
			try
			{
				Microsoft.Extensions.Logging.ILogger logger = Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance;
				DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Scripts"));
				string plain = FileReference.Combine(root, "Scripts", "Plain.py").FullName;
				string stored = FileReference.Combine(root, "Scripts", "Stored.xml").FullName;
				File.WriteAllBytes(plain, Ascii("a\r\nb\r\n"));
				File.WriteAllBytes(stored, Ascii("a\r\r\nb\r\r\n"));

				// The takeover: Perforce wrote the text the depot stores with CRLF as CR CR LF, which becomes CR LF, as Lore has it. Noticing
				// it costs nothing extra, and the takeover records which files it was
				Assert.Equal(2, LoreLineEndings.ConvertToLf(project, new[] { plain, stored }, null, logger, System.Threading.CancellationToken.None));
				Assert.Equal(Ascii("a\nb\n"), File.ReadAllBytes(plain));
				Assert.Equal(Ascii("a\r\nb\r\n"), File.ReadAllBytes(stored));
				Assert.True(FileReference.Exists(FileReference.Combine(project.DataFolder, "lore-line-endings-crlf-takeover-stored.txt.gz")));

				// A restore converts the plain file back to CRLF and is killed; the one run again finds both with CRLF, and without the
				// takeover's record couldn't tell which one the depot stores that way
				LoreLineEndings.ConvertFiles(new[] { plain }, LoreLineEndings.TryConvertLfToCrlf, "test", null, logger, System.Threading.CancellationToken.None);
				Assert.False(LoreLineEndings.BeginRestore(project));
				Assert.True(LoreLineEndings.BeginRestore(project));
				HashSet<string> plan = LoreLineEndings.GetStoredCrlfPlan(project, new[] { plain, stored }, new HashSet<string>(), true, logger);
				Assert.Equal(new[] { "Scripts/Stored.xml" }, plan.ToArray());

				// Its second pass gives the depot-stored file the CR CR LF Perforce writes, and the plain one keeps its CRLF
				LoreLineEndings.ConvertFiles(new[] { stored }, LoreLineEndings.TryConvertEveryLfToCrlfOnce, "test", null, logger, System.Threading.CancellationToken.None);
				Assert.Equal(Ascii("a\r\r\nb\r\r\n"), File.ReadAllBytes(stored));
				Assert.Equal(Ascii("a\r\nb\r\n"), File.ReadAllBytes(plain));
			}
			finally
			{
				if (DirectoryReference.Exists(root))
				{
					ClearReadOnly(root.FullName);
					Directory.Delete(root.FullName, true);
				}
			}
		}

		[Fact]
		public void BinaryAlwaysWritableFilesAreNotConverted()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-plusw-types-{Guid.NewGuid():N}"));
			ProjectInfo project = new ProjectInfo(root, "test_client", "", "/Project/Project.uproject", FileReference.Combine(root, "Project", "Project.uproject").FullName, "//Depot/Branch", "//Depot/Branch/Project/Project.uproject", false);
			try
			{
				// Both are +w and look like text with CRLF; Perforce writes the binary+w one as it's stored, so converting it would make it
				// differ from Perforce and from Lore
				DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Localization"));
				string po = FileReference.Combine(root, "Localization", "Category.po").FullName;
				string blob = FileReference.Combine(root, "Localization", "Data.bin").FullName;
				File.WriteAllBytes(po, Ascii("a\r\nb\r\n"));
				File.WriteAllBytes(blob, Ascii("a\r\nb\r\n"));

				List<string> converted = LoreLineEndings.ConvertAlwaysWritableToLf(project, new[] { po, blob }, null, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, System.Threading.CancellationToken.None, new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "Localization/Category.po" });
				Assert.Equal(new[] { po }, converted);
				Assert.Equal(Ascii("a\nb\n"), File.ReadAllBytes(po));
				Assert.Equal(Ascii("a\r\nb\r\n"), File.ReadAllBytes(blob));
				Assert.Equal(new[] { "Localization/Category.po" }, LoreLineEndings.ReadConvertedAlwaysWritable(project));
			}
			finally
			{
				if (DirectoryReference.Exists(root))
				{
					Directory.Delete(root.FullName, true);
				}
			}
		}

		[Fact]
		public void FilesConvertedBeforeACancellationAreRecorded()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-cancel-{Guid.NewGuid():N}"));
			ProjectInfo project = new ProjectInfo(root, "test_client", "", "/Project/Project.uproject", FileReference.Combine(root, "Project", "Project.uproject").FullName, "//Depot/Branch", "//Depot/Branch/Project/Project.uproject", false);
			try
			{
				// Cancelled after the first file is converted: the files already converted are recorded, as the restore needs them to put
				// them back to CRLF; a record written only after a complete conversion would have lost them
				DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Scripts"));
				List<string> files = Enumerable.Range(0, 200).Select(x => FileReference.Combine(root, "Scripts", $"File{x}.py").FullName).ToList();
				foreach (string file in files)
				{
					File.WriteAllBytes(file, Ascii("a\r\nb\r\n"));
				}
				using System.Threading.CancellationTokenSource cancel = new System.Threading.CancellationTokenSource();
				List<string> recorded = new List<string>();
				Assert.ThrowsAny<OperationCanceledException>(() => LoreLineEndings.ConvertFiles(files, bytes =>
				{
					cancel.Cancel();
					return LoreLineEndings.TryConvertCrlfToLf(bytes);
				}, "test", null, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, cancel.Token, null, done => recorded.AddRange(done)));

				int changed = files.Count(x => !File.ReadAllBytes(x).Contains((byte)'\r'));
				Assert.InRange(changed, 1, 199);
				Assert.Equal(changed, recorded.Count);
				Assert.All(recorded, x => Assert.DoesNotContain((byte)'\r', File.ReadAllBytes(x)));
			}
			finally
			{
				if (DirectoryReference.Exists(root))
				{
					ClearReadOnly(root.FullName);
					Directory.Delete(root.FullName, true);
				}
			}
		}

		[Fact]
		public void FilesPerforceTypesAsBinaryAreNotConverted()
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-types-{Guid.NewGuid():N}"));
			ProjectInfo project = new ProjectInfo(root, "test_client", "", "/Project/Project.uproject", FileReference.Combine(root, "Project", "Project.uproject").FullName, "//Depot/Branch", "//Depot/Branch/Project/Project.uproject", false);
			try
			{
				// Both look like text with CRLF; Perforce wrote the binary one as it's stored, so it already matches the depot and Lore
				DirectoryReference.CreateDirectory(DirectoryReference.Combine(root, "Scripts"));
				string text = FileReference.Combine(root, "Scripts", "Tool.py").FullName;
				string binary = FileReference.Combine(root, "Scripts", "Data.txt").FullName;
				File.WriteAllBytes(text, Ascii("a\r\nb\r\n"));
				File.WriteAllBytes(binary, Ascii("a\r\nb\r\n"));

				int converted = LoreLineEndings.ConvertToLf(project, new[] { text, binary }, null, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, System.Threading.CancellationToken.None, new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "Scripts/Tool.py" });
				Assert.Equal(1, converted);
				Assert.Equal(Ascii("a\nb\n"), File.ReadAllBytes(text));
				Assert.Equal(Ascii("a\r\nb\r\n"), File.ReadAllBytes(binary));
				Assert.DoesNotContain("Scripts/Data.txt", LoreLineEndings.ReadConverted(project));
			}
			finally
			{
				if (DirectoryReference.Exists(root))
				{
					ClearReadOnly(root.FullName);
					Directory.Delete(root.FullName, true);
				}
			}
		}

		static void ClearReadOnly(string dir)
		{
			foreach (string file in Directory.EnumerateFiles(dir, "*", SearchOption.AllDirectories))
			{
				File.SetAttributes(file, FileAttributes.Normal);
			}
		}

		[Fact]
		public void InPlaceConversionKeepsTimestampsAndAttributesAndSkipsFilesInUse()
		{
			string dir = Path.Combine(Path.GetTempPath(), $"ugs-lore-inplace-{Guid.NewGuid():N}");
			DirectoryReference dataFolder = new DirectoryReference(Path.Combine(dir, ".ugs"));
			Directory.CreateDirectory(dir);
			try
			{
				DateTime stamp = new DateTime(2026, 1, 2, 3, 4, 5, DateTimeKind.Utc);
				List<string> files = new List<string>();
				for (int idx = 0; idx < 50; idx++)
				{
					string file = Path.Combine(dir, $"File{idx}.h");
					File.WriteAllBytes(file, Ascii($"// {idx}\r\nint x;\r\n"));
					File.SetLastWriteTimeUtc(file, stamp);
					File.SetAttributes(file, FileAttributes.ReadOnly);
					files.Add(file);
				}

				// One file held open by another program without write sharing: skipped, untouched, and nothing left to put back
				string inUse = files[7];
				List<string> converted;
				using (new FileStream(inUse, FileMode.Open, FileAccess.Read, FileShare.Read))
				{
					converted = LoreLineEndings.ConvertFiles(files, LoreLineEndings.TryConvertCrlfToLf, "test", null, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, System.Threading.CancellationToken.None, dataFolder);
				}
				Assert.Equal(files.Where(x => x != inUse).OrderBy(x => x), converted.OrderBy(x => x));
				Assert.Equal(Ascii("// 7\r\nint x;\r\n"), File.ReadAllBytes(inUse));
				Assert.True(File.GetAttributes(inUse).HasFlag(FileAttributes.ReadOnly));
				foreach (string file in converted)
				{
					Assert.DoesNotContain((byte)'\r', File.ReadAllBytes(file));
					Assert.Equal(stamp, File.GetLastWriteTimeUtc(file));
					Assert.True(File.GetAttributes(file).HasFlag(FileAttributes.ReadOnly));
				}
				Assert.False(Directory.Exists(Path.Combine(dataFolder.FullName, "lore-line-endings-journal")));
				Assert.Equal(0, LoreLineEndings.RecoverInterruptedConversions(dataFolder, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance));
			}
			finally
			{
				ClearReadOnly(dir);
				Directory.Delete(dir, true);
			}
		}

		// The journal UGS writes before rewriting a file (LoreLineEndings.WriteJournal): a 4-byte length written last, then the record.
		// killedWhileWriting: the process stopped before the length was written, part way through the record.
		static void WriteJournalRecord(string journalFile, string path, DateTime lastWriteTimeUtc, FileAttributes attributes, byte[] original, bool killedWhileWriting = false)
		{
			using (MemoryStream memory = new MemoryStream())
			{
				using (BinaryWriter writer = new BinaryWriter(memory, Encoding.UTF8, leaveOpen: true))
				{
					writer.Write(path);
					writer.Write(lastWriteTimeUtc.Ticks);
					writer.Write((int)attributes);
					writer.Write(original.Length);
					writer.Write(original);
				}
				byte[] record = memory.ToArray();
				byte[] header = BitConverter.GetBytes(killedWhileWriting ? 0 : record.Length);
				File.WriteAllBytes(journalFile, header.Concat(killedWhileWriting ? record.Take(record.Length / 2) : record).ToArray());
			}
		}

		[Fact]
		public void InterruptedInPlaceConversionIsPutBack()
		{
			string dir = Path.Combine(Path.GetTempPath(), $"ugs-lore-recover-{Guid.NewGuid():N}");
			DirectoryReference dataFolder = new DirectoryReference(Path.Combine(dir, ".ugs"));
			string journalDir = Path.Combine(dataFolder.FullName, "lore-line-endings-journal");
			Directory.CreateDirectory(journalDir);
			try
			{
				DateTime stamp = new DateTime(2026, 1, 2, 3, 4, 5, DateTimeKind.Utc);
				byte[] original = Ascii("// a\r\n// b\r\n");

				// Killed half way through rewriting: the file is writable with part of the new content
				string halfWritten = Path.Combine(dir, "Half.h");
				File.WriteAllBytes(halfWritten, Ascii("// a\n// "));
				WriteJournalRecord(Path.Combine(journalDir, "journal-0.bin"), halfWritten, stamp, FileAttributes.ReadOnly | FileAttributes.Archive, original);

				// Killed while writing the journal: the file wasn't touched yet
				string untouched = Path.Combine(dir, "Untouched.h");
				File.WriteAllBytes(untouched, original);
				WriteJournalRecord(Path.Combine(journalDir, "journal-1.bin"), untouched, stamp, FileAttributes.ReadOnly, Ascii("something else\r\n"), killedWhileWriting: true);

				Assert.Equal(1, LoreLineEndings.RecoverInterruptedConversions(dataFolder, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance));
				Assert.Equal(original, File.ReadAllBytes(halfWritten));
				Assert.Equal(stamp, File.GetLastWriteTimeUtc(halfWritten));
				Assert.True(File.GetAttributes(halfWritten).HasFlag(FileAttributes.ReadOnly));
				Assert.Equal(original, File.ReadAllBytes(untouched));
				Assert.False(Directory.Exists(journalDir));
			}
			finally
			{
				ClearReadOnly(dir);
				Directory.Delete(dir, true);
			}
		}
	}
}
