// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Runtime.InteropServices;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Resolves a source line to the MSVC-mangled name of its enclosing function, via libclang -
	/// line-accurate, no name needed up front. Matches lcov's own FN: names (see LcovData), so
	/// CoverageChecker can look up a FunctionRange by name when line-based diff matching can't be
	/// trusted (FunctionRange.Confidence/EndLineConfidence).
	///
	/// Used as an optional rescue path from CoverageChecker.CheckCoverage via GetNameResolver/
	/// GetCompileArgs (see ClangNameResolutionContext for how the matching libclang.dll and real
	/// per-file compile args get resolved).
	///
	/// Parsing a translation unit (~10-15s) dominates cost, not the AST walk - so one
	/// CXTranslationUnit and its function-extent index are cached per file and reused for every
	/// lookup in that file. Callers should only invoke this for files with a suspect range in a CL,
	/// not per changed line.
	///
	/// On cache miss, walks the whole AST once (clang_visitChildren), recording each function-like
	/// cursor's [StartLine, EndLine] extent and mangled name; a lookup picks the smallest extent
	/// containing the line. A point-cursor lookup (clang_getCursor(Line, 1) then walk up semantic
	/// parents) was tried first but misattributed lines whose signature starts with a type reference
	/// (e.g. "FThread::", "uint32") - clang_getCursor returns a bare TypeRef there, which has no
	/// usable semantic-parent chain. The AST walk never queries a column, so it's immune to that.
	/// </summary>
	public sealed class ClangFunctionNameResolver : IDisposable
	{
		private readonly string LibClangPath;
		private readonly IntPtr Index;
		private readonly Dictionary<string, IntPtr> TranslationUnitsByPath = new Dictionary<string, IntPtr>(StringComparer.OrdinalIgnoreCase);
		private readonly Dictionary<string, List<FunctionExtent>> FunctionExtentsByPath = new Dictionary<string, List<FunctionExtent>>(StringComparer.OrdinalIgnoreCase);

		// CXCursorKind values treated as "a function" during the walk (Index.h). Non-function
		// containers (namespace/class/TU) are still recursed into (VisitChild) since they may hold
		// nested function-like cursors (inline methods, etc.).
		private static readonly HashSet<int> FunctionLikeCursorKinds = new HashSet<int>
		{
			8,  // CXCursor_FunctionDecl
			21, // CXCursor_CXXMethod
			24, // CXCursor_Constructor
			25, // CXCursor_Destructor
			26, // CXCursor_ConversionFunction
			30, // CXCursor_FunctionTemplate
		};

		private sealed class FunctionExtent
		{
			public uint StartLine, EndLine;
			// Usually one entry. A destructor can have several valid MS-ABI manglings; all are kept
			// since this resolver can't tell which lcov instrumented (see ResolveDestructorManglings) -
			// the caller tries each in order.
			public List<string> MangledNames;
		}

		/// <summary>Cumulative time in clang_parseTranslationUnit (one parse per file, see TU cache) -
		/// the expensive part of this rescue path.</summary>
		public long TotalParseMs { get; private set; }

		public ClangFunctionNameResolver(string LibClangPath)
		{
			this.LibClangPath = LibClangPath;
			NativeLibrary.SetDllImportResolver(typeof(ClangFunctionNameResolver).Assembly, ResolveLibClang);
			Index = clang_createIndex(0, 0);
		}

		private IntPtr ResolveLibClang(string LibraryName, System.Reflection.Assembly Assembly, DllImportSearchPath? SearchPath)
		{
			return LibraryName == "libclang" && NativeLibrary.TryLoad(LibClangPath, out IntPtr Handle) ? Handle : IntPtr.Zero;
		}

		/// <summary>
		/// Returns the mangled name of the function enclosing <paramref name="Line"/> in
		/// <paramref name="LocalPath"/>, or null if unresolved. Convenience wrapper over
		/// <see cref="ResolveEnclosingMangledNames"/> that returns only the first candidate (see
		/// that method for the destructor multi-mangling case this skips).
		/// </summary>
		public string ResolveEnclosingMangledName(string LocalPath, int Line, string[] CompileArgs, string WorkingDirectory = null)
		{
			return ResolveEnclosingMangledNames(LocalPath, Line, CompileArgs, WorkingDirectory).FirstOrDefault();
		}

		/// <summary>
		/// Returns mangled name candidate(s), in preference order, for the function enclosing
		/// <paramref name="Line"/> in <paramref name="LocalPath"/> - empty if unresolved. Usually one
		/// entry; more than one only for a destructor (see ResolveDestructorManglings) - caller
		/// should try each against its own name table rather than trusting the first blindly.
		/// <paramref name="CompileArgs"/> must be the real clang-cl args for this file (includes,
		/// defines, /std) - an incomplete list can silently produce a wrong but successfully-parsed
		/// mangled name. <paramref name="WorkingDirectory"/> should be the cwd UBT compiled with
		/// (CompileArgs may carry relative paths); clang_parseTranslationUnit has no separate cwd
		/// param, so this process's cwd is switched there for the parse call only, then restored.
		/// </summary>
		public IReadOnlyList<string> ResolveEnclosingMangledNames(string LocalPath, int Line, string[] CompileArgs, string WorkingDirectory = null)
		{
			if (!TranslationUnitsByPath.TryGetValue(LocalPath, out IntPtr TU))
			{
				string PreviousDirectory = WorkingDirectory != null ? System.IO.Directory.GetCurrentDirectory() : null;
				Stopwatch Timer = Stopwatch.StartNew();
				try
				{
					if (WorkingDirectory != null)
					{
						System.IO.Directory.SetCurrentDirectory(WorkingDirectory);
					}
					TU = clang_parseTranslationUnit(Index, LocalPath, CompileArgs, CompileArgs.Length, IntPtr.Zero, 0, 0x1 /* CXTranslationUnit_DetailedPreprocessingRecord */);
				}
				finally
				{
					if (PreviousDirectory != null)
					{
						System.IO.Directory.SetCurrentDirectory(PreviousDirectory);
					}
					TotalParseMs += Timer.ElapsedMilliseconds;
				}
				TranslationUnitsByPath[LocalPath] = TU;
				FunctionExtentsByPath[LocalPath] = TU != IntPtr.Zero ? BuildFunctionExtents(TU) : new List<FunctionExtent>();
			}
			if (TU == IntPtr.Zero)
			{
				return Array.Empty<string>();
			}

			FunctionExtent Best = null;
			foreach (FunctionExtent Candidate in FunctionExtentsByPath[LocalPath])
			{
				if (Line >= Candidate.StartLine && Line <= Candidate.EndLine
					&& (Best == null || (Candidate.EndLine - Candidate.StartLine) < (Best.EndLine - Best.StartLine)))
				{
					Best = Candidate;
				}
			}
			return (IReadOnlyList<string>)Best?.MangledNames ?? Array.Empty<string>();
		}

		// One-time per-file AST walk: records every function-like cursor written in LocalPath itself
		// (clang_Location_isFromMainFile excludes header-pulled decls) with its mangled name and
		// [StartLine, EndLine] extent. Out-of-line definitions are direct TU children; inline methods
		// need recursing into their class/namespace (see VisitChild).
		private List<FunctionExtent> BuildFunctionExtents(IntPtr TU)
		{
			List<FunctionExtent> Extents = new List<FunctionExtent>();
			GCHandle Handle = GCHandle.Alloc(Extents);
			try
			{
				CXCursorVisitorDelegate Visitor = VisitChild;
				clang_visitChildren(clang_getTranslationUnitCursor(TU), Visitor, GCHandle.ToIntPtr(Handle));
				GC.KeepAlive(Visitor);
			}
			finally
			{
				Handle.Free();
			}
			return Extents;
		}

		private static int VisitChild(CXCursor Cursor, CXCursor Parent, IntPtr ClientData)
		{
			// A class/namespace body can't span files - skip recursing into headers entirely.
			if (clang_Location_isFromMainFile(clang_getCursorLocation(Cursor)) == 0)
			{
				return 1; // CXChildVisit_Continue
			}

			if (FunctionLikeCursorKinds.Contains(Cursor.kind))
			{
				CXSourceRange Extent = clang_getCursorExtent(Cursor);
				clang_getExpansionLocation(clang_getRangeStart(Extent), out _, out uint StartLine, out _, out _);
				clang_getExpansionLocation(clang_getRangeEnd(Extent), out _, out uint EndLine, out _, out _);
				List<string> Names = Cursor.kind == 25 /* CXCursor_Destructor */ ? ResolveDestructorManglings(Cursor) : ResolveSingleManglingList(Cursor);
				if (Names.Count > 0)
				{
					List<FunctionExtent> Extents = (List<FunctionExtent>)GCHandle.FromIntPtr(ClientData).Target;
					Extents.Add(new FunctionExtent { StartLine = StartLine, EndLine = EndLine, MangledNames = Names });
				}
				return 1; // CXChildVisit_Continue - no need to descend into the body itself.
			}

			return 2; // CXChildVisit_Recurse - look for nested function-like cursors.
		}

		private static string ResolveSingleMangling(CXCursor Cursor)
		{
			CXString Mangled = clang_Cursor_getMangling(Cursor);
			string Name = Marshal.PtrToStringAnsi(clang_getCString(Mangled));
			clang_disposeString(Mangled);
			return Name;
		}

		private static List<string> ResolveSingleManglingList(CXCursor Cursor)
		{
			string Name = ResolveSingleMangling(Cursor);
			return Name != null ? new List<string> { Name } : new List<string>();
		}

		// clang_Cursor_getMangling (singular) can return the wrong form for a destructor (e.g. the
		// vbase mangling when lcov recorded the complete-object one). clang_Cursor_getCXXManglings
		// (plural) enumerates every MS-ABI form; all are returned, "??1" first as the common case,
		// for the caller (which has lcov's names) to try in turn.
		private static List<string> ResolveDestructorManglings(CXCursor Cursor)
		{
			IntPtr SetPtr = clang_Cursor_getCXXManglings(Cursor);
			if (SetPtr != IntPtr.Zero)
			{
				try
				{
					CXStringSet Set = Marshal.PtrToStructure<CXStringSet>(SetPtr);
					int Stride = Marshal.SizeOf<CXString>();
					List<string> Candidates = new List<string>();
					for (int Idx = 0; Idx < Set.Count; ++Idx)
					{
						CXString Entry = Marshal.PtrToStructure<CXString>(Set.Strings + Idx * Stride);
						string Candidate = Marshal.PtrToStringAnsi(clang_getCString(Entry));
						if (Candidate != null)
						{
							Candidates.Add(Candidate);
						}
					}
					if (Candidates.Count > 0)
					{
						// "??1" (complete-object) first - common case; caller tries all in order.
						return Candidates.OrderByDescending(C => C.StartsWith("??1", StringComparison.Ordinal)).ToList();
					}
				}
				finally
				{
					clang_disposeStringSet(SetPtr);
				}
			}
			// No multi-mangling set - fall back to the single-mangling API.
			return ResolveSingleManglingList(Cursor);
		}

		public void Dispose()
		{
			foreach (IntPtr TU in TranslationUnitsByPath.Values)
			{
				if (TU != IntPtr.Zero)
				{
					clang_disposeTranslationUnit(TU);
				}
			}
			TranslationUnitsByPath.Clear();
			if (Index != IntPtr.Zero)
			{
				clang_disposeIndex(Index);
			}
		}

		[StructLayout(LayoutKind.Sequential)]
		private struct CXSourceLocation
		{
			public IntPtr Ptr0, Ptr1;
			public uint IntData;
		}

		[StructLayout(LayoutKind.Sequential)]
		private struct CXSourceRange
		{
			public IntPtr Ptr0, Ptr1;
			public uint Begin_int_data, End_int_data;
		}

		[StructLayout(LayoutKind.Sequential)]
		private struct CXCursor
		{
			public int kind;
			public int xdata;
			public IntPtr data0, data1, data2;
		}

		[StructLayout(LayoutKind.Sequential)]
		private struct CXString
		{
			public IntPtr Data;
			public uint PrivateFlags;
		}

		[StructLayout(LayoutKind.Sequential)]
		private struct CXStringSet
		{
			public IntPtr Strings; // CXString*
			public uint Count;
		}

		[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
		private delegate int CXCursorVisitorDelegate(CXCursor Cursor, CXCursor Parent, IntPtr ClientData);

		[DllImport("libclang")] private static extern IntPtr clang_createIndex(int excludeDeclarationsFromPCH, int displayDiagnostics);
		[DllImport("libclang")] private static extern void clang_disposeIndex(IntPtr index);
		[DllImport("libclang", CharSet = CharSet.Ansi)]
		private static extern IntPtr clang_parseTranslationUnit(IntPtr CIdx, string source_filename, string[] command_line_args, int num_command_line_args, IntPtr unsaved_files, uint num_unsaved_files, uint options);
		[DllImport("libclang")] private static extern void clang_disposeTranslationUnit(IntPtr TU);
		[DllImport("libclang")] private static extern CXCursor clang_getTranslationUnitCursor(IntPtr TU);
		[DllImport("libclang")] private static extern uint clang_visitChildren(CXCursor Parent, CXCursorVisitorDelegate Visitor, IntPtr ClientData);
		[DllImport("libclang")] private static extern CXSourceLocation clang_getCursorLocation(CXCursor Cursor);
		[DllImport("libclang")] private static extern uint clang_Location_isFromMainFile(CXSourceLocation Location);
		[DllImport("libclang")] private static extern CXSourceRange clang_getCursorExtent(CXCursor Cursor);
		[DllImport("libclang")] private static extern CXSourceLocation clang_getRangeStart(CXSourceRange Range);
		[DllImport("libclang")] private static extern CXSourceLocation clang_getRangeEnd(CXSourceRange Range);
		[DllImport("libclang")] private static extern void clang_getExpansionLocation(CXSourceLocation Location, out IntPtr File, out uint Line, out uint Column, out uint Offset);
		[DllImport("libclang")] private static extern CXString clang_Cursor_getMangling(CXCursor cursor);
		[DllImport("libclang")] private static extern IntPtr clang_Cursor_getCXXManglings(CXCursor cursor);
		[DllImport("libclang")] private static extern void clang_disposeStringSet(IntPtr set);
		[DllImport("libclang")] private static extern IntPtr clang_getCString(CXString str);
		[DllImport("libclang")] private static extern void clang_disposeString(CXString str);
	}
}
