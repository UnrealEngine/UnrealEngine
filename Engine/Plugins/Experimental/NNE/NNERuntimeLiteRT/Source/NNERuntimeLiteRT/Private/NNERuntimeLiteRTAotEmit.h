// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/UniquePtr.h"

#include "NNERuntimeLiteRTAotCompiler.h"
#include "NNERuntimeLiteRTModelData.h"
#include "NNERuntimeLiteRTNpuVendor.h"

namespace UE::NNERuntimeLiteRT::Private
{
	/** Outcome of a single AOT compile attempt. */
	enum class EAotCompileResult : uint8
	{
		Success,   // OutBytes holds the AOT .tflite
		Failed,    // compile failed (missing host DLL, unsupported SoC, timeout, compiler crash); see OutError
	};

	/** One AOT compile request handed to the compiler seam. */
	struct FAotCompileRequest
	{
		TConstArrayView64<uint8> PlainTflite;         // source model (the plain .tflite embedded in the blob)
		const FNpuVendorIdentity* Vendor = nullptr;   // registry entry (or a static test identity); must outlive the request
		FString SocModel;                             // canonical target SoC, e.g. "SM8850"
	};

	/**
	 * Cook-time AOT compiler seam. The real implementation wraps the LiteRtAot host library (only on
	 * WITH_NNE_LITERT_AOT_HOST platforms); tests substitute a fake so the cook decision matrix is
	 * exercised without the host toolchain.
	 */
	class ILiteRTAotCompiler
	{
	public:
		virtual ~ILiteRTAotCompiler() = default;

		/**
		 * Compiles Request.PlainTflite for Request.SocModel. On Success fills OutBytes and OutToolchain
		 * (the identity of the toolchain that produced the bytes, recorded in the variant manifest);
		 * else sets OutError. A Success without toolchain identity is refused by EmitAotVariants.
		 */
		virtual EAotCompileResult Compile(const FAotCompileRequest& Request, TArray64<uint8>& OutBytes, FAotToolchainManifest& OutToolchain, FString& OutError) = 0;
	};

	/** One vendor x SoC target the cook will attempt to AOT-compile. */
	struct FAotCompileTarget
	{
		const FNpuVendorIdentity* Vendor = nullptr;   // never null; its bSupportsJit decides warn-and-omit vs hard error (see EmitAotVariants)
		FString SocModel;                             // canonical
	};

	/** Structured result of an emit pass; every omitted variant carries a stable reason. */
	struct FAotEmitSummary
	{
		int32 RequestedCount = 0;
		int32 EmittedCount = 0;
		TArray<FString> EmittedSocs;   // SoCs that produced a variant
		TArray<FString> MissingSocs;   // requested SoCs that did not (failed or omitted)
		TArray<FString> Reasons;       // one "<soc>: <reason>" line per missing SoC
		bool bHardError = false;       // a target hit HardError policy, or a required/strict zero-emit
		FString FinalDecision;         // compact one-line summary for the cook log
	};

	/**
	 * Emits AOT variants into ModelData for each target and fills Summary. Call it only when the
	 * model requests AOT. A failed target is warn-and-omit only when its vendor supports JIT and
	 * AOT is not required; otherwise it is a hard error. Emitting zero variants (including the
	 * empty-Targets case) is a hard error when AOT is required or the cook is strict.
	 * Returns true if the cook may proceed; false on a hard error (the caller aborts CreateModelData).
	 *
	 * Every emitted variant carries a full FAotVariantManifest: hashes are computed by this function
	 * from the cook's own bytes and request (never trusted from the compiler), versions come from the
	 * compiler's toolchain identity, and TargetPlatform/TargetAbi name the cook target. A compile
	 * that succeeds without toolchain identity is refused (hard error).
	 *
	 * OwnedBuffers backs the appended variant byte views and must stay alive until ModelData.Store()
	 * has serialized the blob. View stability does not depend on the up-front reserve: even if the
	 * outer array reallocates, TArray64's move keeps each heap allocation, so the views stay valid.
	 */
	[[nodiscard]] bool EmitAotVariants(
		FModelData& ModelData,
		TConstArrayView64<uint8> PlainTflite,
		ILiteRTAotCompiler& Compiler,
		TConstArrayView<FAotCompileTarget> Targets,
		bool bRequireAot,
		bool bStrict,
		const FString& TargetPlatform,
		const FString& TargetAbi,
		TArray<TArray64<uint8>>& OwnedBuffers,
		FAotEmitSummary& Summary);

	/** A compiler that fails every request with a fixed reason (e.g. no Windows cook host). Portable. */
	TUniquePtr<ILiteRTAotCompiler> MakeUnavailableAotCompiler(FString Reason);

#if WITH_NNE_LITERT_AOT_HOST
	/** The real compiler, wrapping the LiteRtAot host toolchain via CompileTfliteForNpu. */
	TUniquePtr<ILiteRTAotCompiler> MakeLiteRTAotCompiler();
#endif
}
