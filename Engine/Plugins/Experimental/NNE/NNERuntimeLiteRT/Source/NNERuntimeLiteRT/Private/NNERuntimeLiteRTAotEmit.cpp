// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTAotEmit.h"

#include "CoreMinimal.h"

#if WITH_NNE_LITERT_AOT_HOST
#include "NNERuntimeLiteRTAotCompiler.h"
#endif

namespace UE::NNERuntimeLiteRT::Private
{
	namespace Detail
	{
		/** What the cook does when a single AOT variant cannot be produced for a configured SoC. */
		enum class EAotVariantFailureAction : uint8
		{
			WarnAndOmit,   // ship the model without this variant; the device tries JIT on the plain model
			HardError,     // omit the model's LiteRT data entirely (a cook error only under a strict cook)
		};

		EAotVariantFailureAction ClassifyAotVariantFailure(bool bRequireAot, bool bSupportsJit)
		{
			return (bRequireAot || !bSupportsJit)
				? EAotVariantFailureAction::HardError
				: EAotVariantFailureAction::WarnAndOmit;
		}

		class FUnavailableAotCompiler final : public ILiteRTAotCompiler
		{
		public:
			explicit FUnavailableAotCompiler(FString InReason)
				: Reason(MoveTemp(InReason))
			{
			}

			EAotCompileResult Compile(const FAotCompileRequest&, TArray64<uint8>&, FAotToolchainManifest&, FString& OutError) override
			{
				OutError = Reason;
				return EAotCompileResult::Failed;
			}

		private:
			FString Reason;
		};

#if WITH_NNE_LITERT_AOT_HOST
		class FLiteRTAotCompiler final : public ILiteRTAotCompiler
		{
		public:
			EAotCompileResult Compile(const FAotCompileRequest& Request, TArray64<uint8>& OutBytes, FAotToolchainManifest& OutToolchain, FString& OutError) override
			{
				return CompileTfliteForNpu(Request.PlainTflite, *Request.Vendor, Request.SocModel, OutBytes, &OutToolchain, OutError)
					? EAotCompileResult::Success
					: EAotCompileResult::Failed;
			}
		};
#endif // WITH_NNE_LITERT_AOT_HOST
	}

	bool EmitAotVariants(
		FModelData& ModelData,
		TConstArrayView64<uint8> PlainTflite,
		ILiteRTAotCompiler& Compiler,
		TConstArrayView<FAotCompileTarget> Targets,
		bool bRequireAot,
		bool bStrict,
		const FString& TargetPlatform,
		const FString& TargetAbi,
		TArray<TArray64<uint8>>& OwnedBuffers,
		FAotEmitSummary& Summary)
	{
		Summary = FAotEmitSummary{};
		Summary.RequestedCount = Targets.Num();

		if (static_cast<uint32>(Targets.Num()) > FModelData::MaxAotVariants)
		{
			Summary.bHardError = true;
			Summary.Reasons.Add(FString::Printf(TEXT("%d SoCs configured exceeds the %u-variant blob limit"),
				Targets.Num(), FModelData::MaxAotVariants));
			Summary.FinalDecision = TEXT("hard error: too many AOT variants requested");
			return false;
		}

		// Optimization only: the views stay valid even if this array reallocates (TArray64 moves keep the heap blocks).
		OwnedBuffers.Reserve(OwnedBuffers.Num() + Targets.Num());

		const FSHAHash SourceTfliteHash = HashModelBytes(PlainTflite);

		for (const FAotCompileTarget& Target : Targets)
		{
			check(Target.Vendor);

			FAotCompileRequest Request;
			Request.PlainTflite = PlainTflite;
			Request.Vendor = Target.Vendor;
			Request.SocModel = Target.SocModel;

			TArray64<uint8> Compiled;
			FAotToolchainManifest Toolchain;
			FString Error;
			const EAotCompileResult Result = Compiler.Compile(Request, Compiled, Toolchain, Error);
			const bool bOk = (Result == EAotCompileResult::Success) && FModelData::IsTflite(Compiled);

			// Identity loss is a cook defect, not a per-SoC compile failure: such a variant can never
			// be validated at resolve time, so refuse it regardless of JIT capability.
			if (bOk && (Toolchain.WrapperVersion.IsEmpty() || Toolchain.LiteRTVersion.IsEmpty() || Toolchain.PluginApiVersion.IsEmpty()))
			{
				Summary.bHardError = true;
				Summary.MissingSocs.Add(Target.SocModel);
				Summary.Reasons.Add(FString::Printf(TEXT("%s: compile succeeded but the toolchain identity is incomplete; refusing the variant"), *Target.SocModel));
				continue;
			}

			if (bOk)
			{
				TArray64<uint8>& Stored = OwnedBuffers.Add_GetRef(MoveTemp(Compiled));
				const TConstArrayView64<uint8> StoredView(Stored.GetData(), Stored.Num());

				FAotVariantManifest Manifest;
				Manifest.VendorManufacturer = Target.Vendor->ManufacturerTag;
				Manifest.SocModel = Target.SocModel;
				Manifest.TargetPlatform = TargetPlatform;
				Manifest.TargetAbi = TargetAbi;
				Manifest.CompilerVersion = Toolchain.WrapperVersion;
				Manifest.CompilerPluginVersion = Toolchain.PluginSdkVersion.IsEmpty()
					? Toolchain.PluginApiVersion
					: FString::Printf(TEXT("%s/%s"), *Toolchain.PluginApiVersion, *Toolchain.PluginSdkVersion);
				Manifest.RuntimeCompatibilityVersion = Toolchain.LiteRTVersion;
				Manifest.SourceTfliteHash = SourceTfliteHash;
				Manifest.CompileOptionsHash = HashCompileOptions(Target.Vendor->ManufacturerTag, Target.SocModel);
				Manifest.PayloadHash = HashModelBytes(StoredView);

				ModelData.AotVariants.Add(FAotVariant{ MoveTemp(Manifest), StoredView });
				Summary.EmittedSocs.Add(Target.SocModel);
				++Summary.EmittedCount;
				continue;
			}

			const FString Reason = (Result == EAotCompileResult::Success)
				? FString(TEXT("compiler returned success but output is not a valid .tflite"))
				: (Error.IsEmpty() ? FString(TEXT("compile failed")) : Error);
			Summary.MissingSocs.Add(Target.SocModel);
			Summary.Reasons.Add(FString::Printf(TEXT("%s: %s"), *Target.SocModel, *Reason));

			if (Detail::ClassifyAotVariantFailure(bRequireAot, Target.Vendor->bSupportsJit) == Detail::EAotVariantFailureAction::HardError)
			{
				Summary.bHardError = true;
			}
		}

		if (Summary.EmittedCount == 0 && (bRequireAot || bStrict))
		{
			Summary.bHardError = true;
			if (Summary.Reasons.IsEmpty())
			{
				Summary.Reasons.Add(TEXT("AOT was requested but no SoC targets were configured"));
			}
		}

		Summary.FinalDecision = FString::Printf(TEXT("AOT %d/%d emitted [%s]%s"),
			Summary.EmittedCount, Summary.RequestedCount,
			*FString::Join(Summary.EmittedSocs, TEXT(",")),
			Summary.bHardError ? TEXT(" -> HARD ERROR") : TEXT(""));

		return !Summary.bHardError;
	}

	TUniquePtr<ILiteRTAotCompiler> MakeUnavailableAotCompiler(FString Reason)
	{
		return MakeUnique<Detail::FUnavailableAotCompiler>(MoveTemp(Reason));
	}

#if WITH_NNE_LITERT_AOT_HOST
	TUniquePtr<ILiteRTAotCompiler> MakeLiteRTAotCompiler()
	{
		return MakeUnique<Detail::FLiteRTAotCompiler>();
	}
#endif
}
