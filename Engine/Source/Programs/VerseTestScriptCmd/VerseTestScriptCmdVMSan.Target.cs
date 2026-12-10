// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildTool;

// AddressSanitizer-instrumented build of the *new VM* VerseTestScriptCmd
// (VerseTestScriptCmdVM). The BPVM already has an ASan build
// (VerseTestScriptCmdSan); this is its new-VM counterpart so VM-side memory
// corruption (UAF, OOB, double-free in the interpreter / libpas allocations)
// produces a symbolized ASan report instead of a silent or far-downstream
// crash. The fuzzer routes a crash to the sanitizer matching the backend it
// crashed on (--sanitizer vm=...VerseTestScriptCmdVMSan.exe).
//
// Build:
//   RunUBT.bat -Target="VerseTestScriptCmdVMSan Win64 Development"
//
// Output: Engine/Binaries/Win64/VerseTestScriptCmdVMSan.exe
//
// Inherits the new-VM configuration (bUseVerseBPVM = false, trace, libpas
// verbose logging) from VerseTestScriptCmdVMTarget and layers on ASan.
//
// IMPORTANT difference from the BPVM-San recipe: BPVM-San disables the AutoRTFM
// compiler (so it builds under MSVC, which ASan supports). We CANNOT do that
// here -- the new-VM headers (VerseVM/VVMWriteBarrier.h, VVMBitMap.h) only
// compile under the AutoRTFM compiler (a Clang fork); under MSVC they fail with
// C2139 (__is_base_of on forward-declared V-types) and C4244. So we keep the
// AutoRTFM/Clang toolchain enabled and add ASan on top -- Clang's ASan is the
// canonical one anyway. (UBSan still off: stock Clang for UBSan isn't installed.)
public class VerseTestScriptCmdVMSanTarget : VerseTestScriptCmdVMTarget
{
	public VerseTestScriptCmdVMSanTarget(TargetInfo Target) : base(Target)
	{
		WindowsPlatform.bEnableAddressSanitizer = true;
		// Keep bUseAutoRTFMCompiler = true (inherited): the new VM needs the
		// Clang-based AutoRTFM toolchain to compile, and Clang supports ASan.
	}
}
