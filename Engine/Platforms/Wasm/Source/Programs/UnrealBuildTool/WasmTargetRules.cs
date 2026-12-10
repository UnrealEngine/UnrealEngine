// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change
	/// <summary>
	/// Wasm-specific target settings
	/// </summary>
	[EpicGames.SourceGenerators.Annotations.ReadOnlyWrapper]
	public partial class WasmTargetRules
	{
		/// <summary>
		/// Keep the wasm64 code but lower it to 32-bit memory at link (-sMEMORY64=2), so browsers without Memory64 run the build.
		/// The heap is capped at 4 GB. -NoWasmLowerMemory64 links real Memory64.
		/// </summary>
		[CommandLine("-WasmLowerMemory64", Value = "true")]
		[CommandLine("-NoWasmLowerMemory64", Value = "false")]
		public bool bLowerMemory64 { get; set; } = true;

		/// <summary>
		/// Initial wasm heap in MB; the heap grows up to MaximumMemoryMB.
		/// </summary>
		[CommandLine("-WasmInitialMemoryMB=")]
		public int InitialMemoryMB { get; set; } = 512;

		/// <summary>
		/// Maximum wasm heap in MB.
		/// </summary>
		[CommandLine("-WasmMaximumMemoryMB=")]
		public int MaximumMemoryMB { get; set; } = 4096;

		/// <summary>
		/// Main (game) thread stack in KB.
		/// </summary>
		public int StackSizeKB { get; set; } = 4096;

		/// <summary>
		/// Default stack of other pthreads in KB.
		/// </summary>
		public int DefaultPthreadStackKB { get; set; } = 1024;

		/// <summary>
		/// A fixed pthread pool size. 0 lets the page pick it per device from the Project Settings.
		/// </summary>
		[CommandLine("-WasmPthreadPoolSize=")]
		public int PthreadPoolSize { get; set; } = 0;

		/// <summary>
		/// Emscripten's allocator (-sMALLOC=).
		/// </summary>
		[CommandLine("-WasmMalloc=")]
		[RequiresUniqueBuildEnvironment]
		public string Malloc { get; set; } = "emmalloc";

		/// <summary>
		/// Compile with WebAssembly SIMD (-msimd128).
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		public bool bSimd128 { get; set; } = true;

		/// <summary>
		/// Emulate SSE through Emscripten's headers (needs bSimd128).
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		public bool bSseEmulation { get; set; } = true;

		/// <summary>
		/// Keep automation tests (WITH_DEV_AUTOMATION_TESTS) in the build.
		/// </summary>
		[CommandLine("-WasmAutomationTests")]
		public bool bAutomationTests { get; set; } = false;

		/// <summary>
		/// Build ICU into game, client and server targets; programs never get it.
		/// </summary>
		[CommandLine("-WasmICU")]
		[RequiresUniqueBuildEnvironment]
		public bool bICU { get; set; } = false;

		/// <summary>
		/// Keep the wasm name section (--profiling-funcs).
		/// </summary>
		[CommandLine("-WasmKeepNames")]
		public bool bKeepNames { get; set; } = false;

		/// <summary>
		/// Write DWARF to a separate file (-gseparate-dwarf).
		/// </summary>
		[CommandLine("-WasmSeparateDwarf")]
		public bool bSeparateDwarf { get; set; } = false;

		/// <summary>
		/// Write the crash backend's symbols (&lt;Game&gt;.wasm.psym) after the link, with `uewasm symbols`.
		/// </summary>
		[CommandLine("-WasmPsym", Value = "true")]
		[CommandLine("-NoWasmPsym", Value = "false")]
		[ConfigFile(ConfigHierarchyType.Engine, "WasmCrashSymbols", "bWritePsym")]
		public bool bWritePsym { get; set; } = Unreal.IsBuildMachine();

		/// <summary>
		/// Add source lines to the .psym: compiles keep DWARF line tables and the link writes them to &lt;Game&gt;.wasm.debug.wasm.
		/// Only in -O1 links (Development, Debug); an optimizing link would lose code quality to keep the DWARF valid.
		/// </summary>
		[CommandLine("-WasmPsymLines", Value = "true")]
		[CommandLine("-NoWasmPsymLines", Value = "false")]
		[ConfigFile(ConfigHierarchyType.Engine, "WasmCrashSymbols", "bPsymLines")]
		[RequiresUniqueBuildEnvironment]
		public bool bPsymLines { get; set; } = Unreal.IsBuildMachine();

		/// <summary>
		/// Non-Shipping links merge identical functions (Binaryen --duplicate-function-elimination).
		/// </summary>
		[CommandLine("-WASMDFE")]
		[CommandLine("-NoWASMDFE", Value = "false")]
		public bool bDuplicateFunctionElimination { get; set; } = true;

		/// <summary>
		/// Compile modules at -Oz/-Os when their OptimizationLevel asks for size.
		/// </summary>
		[CommandLine("-WasmSizeOpt")]
		[RequiresUniqueBuildEnvironment]
		public bool bHonorSizeOptimization { get; set; } = false;

		/// <summary>
		/// em++'s link optimization level; empty is -O3 for Shipping and Test, -O1 otherwise.
		/// </summary>
		[CommandLine("-WasmLinkOpt=")]
		public string LinkOptimization { get; set; } = "";

		/// <summary>
		/// Link-time optimization: empty, "thin" or "full".
		/// </summary>
		[CommandLine("-WASMLTO=")]
		[RequiresUniqueBuildEnvironment]
		public string LTO { get; set; } = "";

		/// <summary>
		/// Extra compiler arguments.
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		public string ExtraCompileArgs { get; set; } = "";

		/// <summary>
		/// Extra linker (em++) arguments.
		/// </summary>
		public string ExtraLinkArgs { get; set; } = "";

		/// <summary>
		/// Hand #canvas to the main pthread (-sOFFSCREENCANVASES_TO_PTHREAD). Off by default: WebRHI's executor owns the canvas on the browser main thread.
		/// </summary>
		public bool bTransferCanvasToPthread { get; set; } = false;
	}

	/// <summary>
	/// Read-only wrapper for Wasm-specific target settings
	/// </summary>
	public partial class ReadOnlyWasmTargetRules
	{
		/// <summary>
		/// Directory containing Wasm-specific third-party source, used from module build files.
		/// </summary>
#pragma warning disable CA1822 // Mark members as static - used in module build files, leave as-is
		public string PlatformThirdPartySourceDirectory => DirectoryReference.Combine(Unreal.EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty").FullName;
#pragma warning restore CA1822
	}

	public partial class TargetRules
	{
		/// <summary>
		/// Wasm-specific target settings.
		/// </summary>
		[ConfigSubObject]
		public WasmTargetRules WasmPlatform { get; init; } = new();
	}

	public partial class ReadOnlyTargetRules
	{
		private ReadOnlyWasmTargetRules? _wasmPlatform = null;

		/// <summary>
		/// Wasm-specific target settings
		/// </summary>
		public ReadOnlyWasmTargetRules WasmPlatform
		{
			get
			{
				_wasmPlatform ??= new ReadOnlyWasmTargetRules(Inner.WasmPlatform);
				return _wasmPlatform;
			}
		}

		/// <summary>
		/// Optimization suffix in the folder names of the prebuilt Wasm libraries
		/// </summary>
#pragma warning disable CA1822 // Mark members as static - used in module build files, leave as-is
		public string WasmOptimizationSuffix => "_O2";

		/// <summary>
		/// Memory mode suffix in the folder names of the prebuilt Wasm libraries
		/// </summary>
		public string WasmMemoryModeSuffix => "b";
#pragma warning restore CA1822
	}
#pragma warning restore IDE1006, SA1305
}
