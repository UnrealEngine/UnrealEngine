// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeLiteRTModel.h"

#if WITH_NNE_RUNTIME_LITERT

#include "HAL/UnrealMemory.h"
#include "NNEModelData.h"
#include "NNERuntimeLiteRTEnvironment.h"
#include "NNERuntimeLiteRTLog.h"
#include "NNERuntimeLiteRTModelData.h"
#include "NNERuntimeLiteRTNpuResolve.h"
#include "NNERuntimeLiteRTNpuSupport.h"
#include "NNERuntimeLiteRTNpuVendor.h"

THIRD_PARTY_INCLUDES_START
// MSVC suppression: C4715 (LiteRT C++ wrappers contain branches that always return
// but the compiler can't prove it), C4722 (litert::LogBeforeAbort destructor —
// v2.1.5 inlined in litert_macros.h; body never returns but upstream doesn't mark
// [[noreturn]]).
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4715)
#pragma warning(disable: 4722)
#endif
#include "litert/cc/litert_buffer_ref.h"
#include "litert/cc/litert_common.h"
#include "litert/cc/litert_compiled_model.h"
#include "litert/cc/litert_element_type.h"
#include "litert/cc/litert_layout.h"
#include "litert/cc/litert_options.h"
#include "litert/cc/litert_ranked_tensor_type.h"
#include "litert/cc/litert_tensor_buffer.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
THIRD_PARTY_INCLUDES_END

namespace UE::NNERuntimeLiteRT::Private
{
	namespace ModelInstanceHelpers
	{
		// Formats a tensor shape as "[d0,d1,...]" for error messages; symbolic dynamic dims (< 0) render as "?".
		FString ToString(const UE::NNE::FSymbolicTensorShape& Shape)
		{
			return TEXT("[") + FString::JoinBy(Shape.GetData(), TEXT(","),
				[](int32 Dim) { return Dim < 0 ? FString(TEXT("?")) : LexToString(Dim); }) + TEXT("]");
		}

		FString ToString(const UE::NNE::FTensorShape& Shape)
		{
			return TEXT("[") + FString::JoinBy(Shape.GetData(), TEXT(","),
				[](uint32 Dim) { return LexToString(Dim); }) + TEXT("]");
		}

		TOptional<ENNETensorDataType> MapLiteRTElementTypeToNNE(litert::ElementType InType)
		{
			switch (InType)
			{
			case litert::ElementType::Float32: return ENNETensorDataType::Float;
			case litert::ElementType::Float16: return ENNETensorDataType::Half;
			case litert::ElementType::Float64: return ENNETensorDataType::Double;
			case litert::ElementType::Int8:    return ENNETensorDataType::Int8;
			case litert::ElementType::Int16:   return ENNETensorDataType::Int16;
			case litert::ElementType::Int32:   return ENNETensorDataType::Int32;
			case litert::ElementType::Int64:   return ENNETensorDataType::Int64;
			case litert::ElementType::UInt8:   return ENNETensorDataType::UInt8;
			case litert::ElementType::UInt16:  return ENNETensorDataType::UInt16;
			case litert::ElementType::UInt32:  return ENNETensorDataType::UInt32;
			case litert::ElementType::UInt64:  return ENNETensorDataType::UInt64;
			case litert::ElementType::Bool:    return ENNETensorDataType::Boolean;
			default:                           return {};
			}
		}

		// Fresh Options per call: CompiledModel::Create takes Options& and Build hands its opaque handles to the C object.
		litert::Expected<litert::CompiledModel> MakeCompiledModel(litert::Environment& LiteRTEnvironment, int AcceleratorMask, TConstArrayView64<uint8> Payload)
		{
			litert::Expected<litert::Options> OptionsOr = litert::Options::Create();
			if (!OptionsOr)
			{
				return litert::Unexpected(MoveTemp(OptionsOr.Error()));
			}
			OptionsOr->SetHardwareAccelerators(litert::HwAcceleratorSet(AcceleratorMask));
			return litert::CompiledModel::Create(LiteRTEnvironment, litert::BufferRef<uint8_t>(Payload.GetData(), static_cast<size_t>(Payload.Num())), *OptionsOr);
		}

		bool EnumerateTensors(const litert::CompiledModel& InCompiledModel, bool bIsInput, TArray<UE::NNE::FTensorDesc>& OutDescs)
		{
			litert::Expected<std::vector<absl::string_view>> NamesOr = bIsInput
				? InCompiledModel.GetSignatureInputNames(/*signature_index=*/0)
				: InCompiledModel.GetSignatureOutputNames(/*signature_index=*/0);
			if (!NamesOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to enumerate %hs tensor names: %hs",
					bIsInput ? "input" : "output", NamesOr.Error().Message().c_str());
				return false;
			}

			OutDescs.Reset();
			const std::vector<absl::string_view>& Names = *NamesOr;
			for (size_t i = 0; i < Names.size(); ++i)
			{
				litert::Expected<litert::RankedTensorType> TypeOr = bIsInput
					? InCompiledModel.GetInputTensorType(/*signature_index=*/0, i)
					: InCompiledModel.GetOutputTensorType(/*signature_index=*/0, i);
				if (!TypeOr)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to query %hs tensor type [%" SIZE_T_FMT "]: %hs",
						bIsInput ? "input" : "output", i, TypeOr.Error().Message().c_str());
					return false;
				}

				// absl::string_view is not null-terminated; convert with the explicit length.
				const FString Name = FString::ConstructFromPtrSize(reinterpret_cast<const UTF8CHAR*>(Names[i].data()), static_cast<int32>(Names[i].size()));

				const TOptional<ENNETensorDataType> DataType = MapLiteRTElementTypeToNNE(TypeOr->ElementType());
				if (!DataType.IsSet())
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "%hs tensor '%ls' has unsupported LiteRT element type %d (no NNE peer)",
						bIsInput ? "Input" : "Output", *Name, static_cast<int>(TypeOr->ElementType()));
					return false;
				}

				const absl::Span<const int32_t> Dims = TypeOr->Layout().Dimensions();
				const TConstArrayView<int32> DimsView(Dims.data(), static_cast<int32>(Dims.size()));
				const UE::NNE::FSymbolicTensorShape Shape = UE::NNE::FSymbolicTensorShape::Make(DimsView);

				OutDescs.Add(UE::NNE::FTensorDesc::Make(Name, Shape, *DataType));
			}

			return true;
		}

		// Validates the caller's binding and returns a ref-counted duplicate of the binding's managed buffer.
		litert::Expected<litert::TensorBuffer> AcquireBoundBuffer(const FTensorBinding& InBinding, const UE::NNE::FTensorBindingCPU& InCaller, int32 InIndex, const ANSICHAR* InDirection)
		{
			if (!InCaller.Data)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: %hs %d binding has null Data but requires %" UINT64_FMT " bytes",
					InDirection, InIndex, InBinding.LogicalSize);
				return litert::Unexpected(kLiteRtStatusErrorInvalidArgument);
			}

			if (InCaller.SizeInBytes < InBinding.LogicalSize)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: %hs %d binding size %" UINT64_FMT " is smaller than the tensor's %" UINT64_FMT " logical bytes",
					InDirection, InIndex, InCaller.SizeInBytes, InBinding.LogicalSize);
				return litert::Unexpected(kLiteRtStatusErrorInvalidArgument);
			}

			litert::Expected<litert::TensorBuffer> DuplicateOr = InBinding.ManagedBuffer->Duplicate();
			if (!DuplicateOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: failed to duplicate managed buffer for %hs %d: %hs",
					InDirection, InIndex, DuplicateOr.Error().Message().c_str());
			}
			UE_CLANG_SUPPRESS
			return DuplicateOr;
		}

		// Bounds the staging memcpy; queried before Lock() so nothing fallible sits between Lock() and Unlock().
		bool FitsPackedSize(const litert::TensorBuffer& InBuffer, uint64 InNumBytes, int32 InIndex, const ANSICHAR* InDirection)
		{
			litert::Expected<size_t> PackedSizeOr = InBuffer.PackedSize();
			if (!PackedSizeOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: failed to query %hs %d packed size: %hs", InDirection, InIndex, PackedSizeOr.Error().Message().c_str());
				return false;
			}
			if (*PackedSizeOr < InNumBytes)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: %hs %d stages %" UINT64_FMT " bytes but its managed buffer holds only %" SIZE_T_FMT, InDirection, InIndex, InNumBytes, *PackedSizeOr);
				return false;
			}
			return true;
		}

		// LiteRT's Write()/Read() convenience helpers discard Unlock()'s status, but for device-backed buffers
		// the unlock performs the actual transfer — so lock/copy/unlock explicitly and propagate the result.
		bool WriteToBuffer(litert::TensorBuffer& InBuffer, const void* InData, uint64 InNumBytes, int32 InIndex)
		{
			if (!FitsPackedSize(InBuffer, InNumBytes, InIndex, "input"))
			{
				return false;
			}
			litert::Expected<void*> MappedOr = InBuffer.Lock(litert::TensorBuffer::LockMode::kWrite);
			if (!MappedOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: failed to lock input %d for writing: %hs", InIndex, MappedOr.Error().Message().c_str());
				return false;
			}
			FMemory::Memcpy(*MappedOr, InData, InNumBytes);
			if (litert::Expected<void> UnlockOr = InBuffer.Unlock(); !UnlockOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: failed to unlock input %d after writing: %hs", InIndex, UnlockOr.Error().Message().c_str());
				return false;
			}
			return true;
		}

		bool ReadFromBuffer(litert::TensorBuffer& InBuffer, void* OutData, uint64 InNumBytes, int32 InIndex)
		{
			if (!FitsPackedSize(InBuffer, InNumBytes, InIndex, "output"))
			{
				return false;
			}
			litert::Expected<void*> MappedOr = InBuffer.Lock(litert::TensorBuffer::LockMode::kRead);
			if (!MappedOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: failed to lock output %d for reading: %hs", InIndex, MappedOr.Error().Message().c_str());
				return false;
			}
			FMemory::Memcpy(OutData, *MappedOr, InNumBytes);
			if (litert::Expected<void> UnlockOr = InBuffer.Unlock(); !UnlockOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: failed to unlock output %d after reading: %hs", InIndex, UnlockOr.Error().Message().c_str());
				return false;
			}
			return true;
		}

		bool AllocateTensorBindings(const litert::CompiledModel& InCompiledModel, bool bIsInput, int32 NumTensors, TArray<FTensorBinding>& OutBindings)
		{
			OutBindings.Reset(NumTensors);

			// CreateInput/OutputBuffers folds the tensor type, the backend's reported requirements, and the
			// runtime layout into the managed allocations (host ones carry XNNPACK's zeroed overread tail, which
			// caller memory can't be assumed to provide — that is why RunSync copies rather than wrapping zero-copy).
			litert::Expected<std::vector<litert::TensorBuffer>> BuffersOr = bIsInput
				? InCompiledModel.CreateInputBuffers(/*signature_index=*/0)
				: InCompiledModel.CreateOutputBuffers(/*signature_index=*/0);
			if (!BuffersOr)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to create managed %hs buffers: %hs",
					bIsInput ? "input" : "output", BuffersOr.Error().Message().c_str());
				return false;
			}

			if (static_cast<int32>(BuffersOr->size()) != NumTensors)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "Created %" SIZE_T_FMT " managed %hs buffers but the model reports %d tensors",
					BuffersOr->size(), bIsInput ? "input" : "output", NumTensors);
				return false;
			}

			for (int32 i = 0; i < NumTensors; ++i)
			{
				litert::Expected<litert::RankedTensorType> TypeOr = bIsInput
					? InCompiledModel.GetInputTensorType(/*signature_index=*/0, i)
					: InCompiledModel.GetOutputTensorType(/*signature_index=*/0, i);
				if (!TypeOr)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to query %hs tensor type [%d] for binding allocation: %hs",
						bIsInput ? "input" : "output", i, TypeOr.Error().Message().c_str());
					return false;
				}

				litert::Expected<size_t> LogicalSizeOr = TypeOr->Bytes();
				if (!LogicalSizeOr)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to compute %hs tensor [%d] logical byte size: %hs",
						bIsInput ? "input" : "output", i, LogicalSizeOr.Error().Message().c_str());
					return false;
				}

				// RunSync stages with flat packed copies; enforce the packed-contiguous assumption on the
				// buffer's effective type (requirement/runtime strides and layout substitutions land there,
				// not on the declared type).
				litert::TensorBuffer& Buffer = (*BuffersOr)[i];
				litert::Expected<litert::RankedTensorType> EffectiveTypeOr = Buffer.TensorType();
				if (!EffectiveTypeOr)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to query managed %hs buffer [%d] effective type: %hs", bIsInput ? "input" : "output", i, EffectiveTypeOr.Error().Message().c_str());
					return false;
				}
				litert::Expected<size_t> PackedSizeOr = Buffer.PackedSize();
				if (!PackedSizeOr)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to query managed %hs buffer [%d] packed size: %hs", bIsInput ? "input" : "output", i, PackedSizeOr.Error().Message().c_str());
					return false;
				}
				litert::Expected<size_t> BufferSizeOr = Buffer.Size();
				if (!BufferSizeOr)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to query managed %hs buffer [%d] size: %hs", bIsInput ? "input" : "output", i, BufferSizeOr.Error().Message().c_str());
					return false;
				}
				if (EffectiveTypeOr->Layout().HasStrides())
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "%hs tensor [%d] uses an explicitly strided layout, which is currently not supported", bIsInput ? "Input" : "Output", i);
					return false;
				}
				if (EffectiveTypeOr->ElementType() != TypeOr->ElementType() || EffectiveTypeOr->Layout().Dimensions() != TypeOr->Layout().Dimensions())
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "%hs tensor [%d] effective runtime type does not match the model's declared type", bIsInput ? "Input" : "Output", i);
					return false;
				}
				if (*PackedSizeOr != *LogicalSizeOr || *BufferSizeOr < *PackedSizeOr)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "%hs tensor [%d] managed-buffer sizes are inconsistent (buffer %" SIZE_T_FMT ", packed %" SIZE_T_FMT ", logical %" SIZE_T_FMT ")",
						bIsInput ? "Input" : "Output", i, *BufferSizeOr, *PackedSizeOr, *LogicalSizeOr);
					return false;
				}

				FTensorBinding Binding;
				Binding.LogicalSize = static_cast<uint64>(*LogicalSizeOr);
				Binding.ManagedBuffer = MakeUnique<litert::TensorBuffer>(MoveTemp(Buffer));
				OutBindings.Add(MoveTemp(Binding));
			}

			return true;
		}
	}

	static const FNpuVendorIdentity* GetActiveNpuVendorForResolve()
	{
		const TConstArrayView<FNpuVendorIdentity> Registry = GetNpuVendorRegistry();
		ensureMsgf(Registry.Num() <= 1, TEXT("NPU vendor registry has %d entries; multi-vendor selection is not implemented, resolving vendor-less (NPU unavailable)"), Registry.Num());
		return Registry.Num() == 1 ? &Registry[0] : nullptr;
	}

	// Compile-time backend selection for TModelInstanceLiteRT.
	template <typename InstanceInterface> struct TLiteRTBackendTraits;

	template <> struct TLiteRTBackendTraits<UE::NNE::IModelInstanceCPU>
	{
		static constexpr int Accelerators = static_cast<int>(litert::HwAccelerators::kCpu);
		static constexpr const TCHAR* Label = TEXT("CPU");
		static constexpr bool bPrefersAotVariant = false;
	};

	template <> struct TLiteRTBackendTraits<UE::NNE::IModelInstanceNPU>
	{
		static constexpr int Accelerators = static_cast<int>(litert::HwAccelerators::kNpu);
		static constexpr const TCHAR* Label = TEXT("NPU");
		static constexpr bool bPrefersAotVariant = true;
	};

	template <typename InstanceInterface>
	TModelInstanceLiteRT<InstanceInterface>::TModelInstanceLiteRT(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData)
		: Environment(InEnvironment)
		, SharedModelData(InSharedModelData)
	{
	}

	template <typename InstanceInterface>
	TSharedPtr<TModelInstanceLiteRT<InstanceInterface>> TModelInstanceLiteRT<InstanceInterface>::Make(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData)
	{
		TSharedPtr<TModelInstanceLiteRT> Instance = MakeShareable(new TModelInstanceLiteRT(InEnvironment, InSharedModelData));
		if (!Instance->Init())
		{
			return {};
		}
		return Instance;
	}

	template <typename InstanceInterface>
	TModelInstanceLiteRT<InstanceInterface>::~TModelInstanceLiteRT() = default;

	template <typename InstanceInterface>
	bool TModelInstanceLiteRT<InstanceInterface>::Init()
	{
		FModelData ModelData;
		if (!ModelData.Load(SharedModelData->GetView()))
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to load LiteRT model data (blob too small, header mismatch, or .tflite identifier missing).");
			return false;
		}

		constexpr bool bPreferAot = TLiteRTBackendTraits<InstanceInterface>::bPrefersAotVariant;
		TConstArrayView64<uint8> Payload = ModelData.FileData;
		bool bUsingAot = false;
		bool bJitPermitted = true; // CPU: always true

		if constexpr (bPreferAot)
		{
			if (!ensureMsgf(PLATFORM_ANDROID && PLATFORM_ANDROID_ARM64, TEXT("NPU payload resolve executed outside Android arm64-v8a")))
			{
				return false;
			}

			const FNpuVendorIdentity* Vendor = GetActiveNpuVendorForResolve();

			FNpuResolveInputs ResolveInputs;
			ResolveInputs.DeviceSocModel = GetDeviceSocModel();
			ResolveInputs.VendorTag = Vendor ? FString(Vendor->VendorTag) : FString();
			ResolveInputs.VendorManufacturer = Vendor ? FString(Vendor->ManufacturerTag) : FString();
			ResolveInputs.TargetPlatform = TEXT("Android");
			ResolveInputs.TargetAbi = TEXT("arm64-v8a");
			ResolveInputs.RuntimeVersion = LiteRTRuntimeCompatibilityVersion;
			ResolveInputs.bVendorSupportsJit = Vendor && Vendor->bSupportsJit;
			ResolveInputs.bJitLibsPresent = Environment->NpuDispatchSetup.IsSet() && Environment->NpuDispatchSetup->bJitCompilerPresent;

			const FNpuResolveResult Resolved = ResolveNpuPayload(ModelData, ResolveInputs);
			bJitPermitted = !ModelData.bRequireAot && ResolveInputs.bVendorSupportsJit && ResolveInputs.bJitLibsPresent;

			if (Resolved.Action == ENpuResolveAction::UseAotVariant && !ModelData.AotVariants.IsValidIndex(Resolved.VariantIndex))
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "NPU resolve returned invalid AOT variant index %d (%d variants)", Resolved.VariantIndex, ModelData.AotVariants.Num());
				return false;
			}

			FString VariantDetail;
			if (Resolved.Action == ENpuResolveAction::UseAotVariant)
			{
				const FAotVariantManifest& Manifest = ModelData.AotVariants[Resolved.VariantIndex].Manifest;
				VariantDetail = FString::Printf(TEXT(" payload_sha=%ls compiler='%ls'"),
					*Manifest.PayloadHash.ToString(), *Manifest.CompilerVersion);
			}

			UE_LOGF(LogNNERuntimeLiteRT, Verbose,
				"NPU resolve: vendor='%ls' device_soc='%ls' require_aot=%d jit_libs=%d -> %ls (%ls)%ls",
				*ResolveInputs.VendorTag, *ResolveInputs.DeviceSocModel, ModelData.bRequireAot ? 1 : 0,
				ResolveInputs.bJitLibsPresent ? 1 : 0, ToString(Resolved.Action), *Resolved.Reason, *VariantDetail);

			switch (Resolved.Action)
			{
			case ENpuResolveAction::UseAotVariant:
				Payload = ModelData.AotVariants[Resolved.VariantIndex].Bytes;
				bUsingAot = true;
				break;
			case ENpuResolveAction::UseJitPlain:
				if (!bJitPermitted)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Error, "NPU resolve selected UseJitPlain although local policy forbids JIT");
					return false;
				}
				break;
			case ENpuResolveAction::Unavailable:
				UE_LOGF(LogNNERuntimeLiteRT, Error, "NPU model unavailable: %ls", *Resolved.Reason);
				return false;
			default:
				UE_LOGF(LogNNERuntimeLiteRT, Error, "NPU resolve returned unknown action %d", static_cast<int32>(Resolved.Action));
				return false;
			}
		}

		// LiteRT reads the model straight from this buffer (no copy) for the CompiledModel's whole lifetime;
		// safe because every FModelData payload is a view into SharedModelData, which this instance retains.
		litert::Expected<litert::CompiledModel> CompiledOr = ModelInstanceHelpers::MakeCompiledModel(Environment->LiteRTEnvironment.GetValue(), TLiteRTBackendTraits<InstanceInterface>::Accelerators, Payload);

		if (!CompiledOr && bUsingAot && bJitPermitted)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "AOT variant failed to load: %hs; falling back to the plain model (JIT)", CompiledOr.Error().Message().c_str());
			Payload = ModelData.FileData;
			bUsingAot = false;

			CompiledOr = ModelInstanceHelpers::MakeCompiledModel(Environment->LiteRTEnvironment.GetValue(), TLiteRTBackendTraits<InstanceInterface>::Accelerators, Payload);
		}
		else if (!CompiledOr && bUsingAot)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "AOT variant failed to load and JIT fallback is not permitted: %hs", CompiledOr.Error().Message().c_str());
			return false;
		}
		if (!CompiledOr)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "litert::CompiledModel::Create failed: %hs", CompiledOr.Error().Message().c_str());
			return false;
		}

		CompiledModel = MakeUnique<litert::CompiledModel>(MoveTemp(*CompiledOr));

		UE_LOGF(LogNNERuntimeLiteRT, Verbose, "litert::CompiledModel created (%ls, %ls, %" INT64_FMT " bytes .tflite payload)", TLiteRTBackendTraits<InstanceInterface>::Label, bUsingAot ? TEXT("AOT") : TEXT("plain/JIT"), Payload.Num());

		if (const size_t NumSigs = CompiledModel->GetNumSignatures(); NumSigs != 1)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "Model has %" SIZE_T_FMT " signatures; NNERuntimeLiteRT currently supports single-signature models only.", NumSigs);
			return false;
		}

		if (!ModelInstanceHelpers::EnumerateTensors(*CompiledModel, /*bIsInput=*/true,  InputSymbolicDescs))  { return false; }
		if (!ModelInstanceHelpers::EnumerateTensors(*CompiledModel, /*bIsInput=*/false, OutputSymbolicDescs)) { return false; }

		if (!ModelInstanceHelpers::AllocateTensorBindings(*CompiledModel, /*bIsInput=*/true, InputSymbolicDescs.Num(), InputBindings)) { return false; }
		if (!ModelInstanceHelpers::AllocateTensorBindings(*CompiledModel, /*bIsInput=*/false, OutputSymbolicDescs.Num(), OutputBindings)) { return false; }

		UE_LOGF(LogNNERuntimeLiteRT, Verbose, "LiteRT %ls instance ready: %d inputs, %d outputs", TLiteRTBackendTraits<InstanceInterface>::Label, InputSymbolicDescs.Num(), OutputSymbolicDescs.Num());

		return true;
	}

	template <typename InstanceInterface>
	TConstArrayView<UE::NNE::FTensorDesc> TModelInstanceLiteRT<InstanceInterface>::GetInputTensorDescs() const
	{
		return InputSymbolicDescs;
	}

	template <typename InstanceInterface>
	TConstArrayView<UE::NNE::FTensorDesc> TModelInstanceLiteRT<InstanceInterface>::GetOutputTensorDescs() const
	{
		return OutputSymbolicDescs;
	}

	template <typename InstanceInterface>
	TConstArrayView<UE::NNE::FTensorShape> TModelInstanceLiteRT<InstanceInterface>::GetInputTensorShapes() const
	{
		return InputConcreteShapes;
	}

	template <typename InstanceInterface>
	TConstArrayView<UE::NNE::FTensorShape> TModelInstanceLiteRT<InstanceInterface>::GetOutputTensorShapes() const
	{
		return OutputConcreteShapes;
	}

	template <typename InstanceInterface>
	typename TModelInstanceLiteRT<InstanceInterface>::ESetInputTensorShapesStatus TModelInstanceLiteRT<InstanceInterface>::SetInputTensorShapes(TConstArrayView<UE::NNE::FTensorShape> InInputShapes)
	{
		if (InInputShapes.Num() != InputSymbolicDescs.Num())
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "SetInputTensorShapes: expected %d inputs, got %d", InputSymbolicDescs.Num(), InInputShapes.Num());
			return ESetInputTensorShapesStatus::Fail;
		}

		for (int32 i = 0; i < InInputShapes.Num(); ++i)
		{
			const UE::NNE::FTensorDesc& Desc = InputSymbolicDescs[i];
			const UE::NNE::FTensorShape& Shape = InInputShapes[i];

			if (!Desc.GetShape().IsConcrete())
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "SetInputTensorShapes: input %d ('%ls') has a dynamic shape, which is currently not supported", i, *Desc.GetName());
				return ESetInputTensorShapesStatus::Fail;
			}

			if (!Shape.IsCompatibleWith(Desc.GetShape()))
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "SetInputTensorShapes: input %d ('%ls') shape %ls is not compatible with the model's symbolic shape %ls",
					i, *Desc.GetName(), *ModelInstanceHelpers::ToString(Shape), *ModelInstanceHelpers::ToString(Desc.GetShape()));
				return ESetInputTensorShapesStatus::Fail;
			}

			if (Shape.Volume() == 0)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "SetInputTensorShapes: input %d ('%ls') has a zero dimension", i, *Desc.GetName());
				return ESetInputTensorShapesStatus::Fail;
			}
		}

		// Outputs are static, so concretize each now for GetOutputTensorShapes to return. Build into a
		// temporary so a failed call leaves any previously set shapes intact.
		TArray<UE::NNE::FTensorShape> NewOutputShapes;
		NewOutputShapes.Reserve(OutputSymbolicDescs.Num());
		for (const UE::NNE::FTensorDesc& Desc : OutputSymbolicDescs)
		{
			if (!Desc.GetShape().IsConcrete())
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "SetInputTensorShapes: output ('%ls') has a dynamic shape, which is currently not supported", *Desc.GetName());
				return ESetInputTensorShapesStatus::Fail;
			}
			NewOutputShapes.Add(UE::NNE::FTensorShape::MakeFromSymbolic(Desc.GetShape()));
		}

		InputConcreteShapes = InInputShapes;
		OutputConcreteShapes = MoveTemp(NewOutputShapes);
		bShapesSet = true;
		return ESetInputTensorShapesStatus::Ok;
	}

	template <typename InstanceInterface>
	typename TModelInstanceLiteRT<InstanceInterface>::ERunSyncStatus TModelInstanceLiteRT<InstanceInterface>::RunSync(TConstArrayView<UE::NNE::FTensorBindingCPU> InInputBindings, TConstArrayView<UE::NNE::FTensorBindingCPU> InOutputBindings)
	{
		if (!bShapesSet)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: SetInputTensorShapes was not successfully called");
			return ERunSyncStatus::Fail;
		}

		if (InInputBindings.Num() != InputBindings.Num())
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: input binding count %d does not match model's %d inputs", InInputBindings.Num(), InputBindings.Num());
			return ERunSyncStatus::Fail;
		}

		if (InOutputBindings.Num() != OutputBindings.Num())
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "RunSync: output binding count %d does not match model's %d outputs", InOutputBindings.Num(), OutputBindings.Num());
			return ERunSyncStatus::Fail;
		}

		TArray<litert::TensorBuffer> InputTensorBuffers;
		InputTensorBuffers.Reserve(InInputBindings.Num());
		for (int32 i = 0; i < InInputBindings.Num(); ++i)
		{
			litert::Expected<litert::TensorBuffer> BufferOr = ModelInstanceHelpers::AcquireBoundBuffer(InputBindings[i], InInputBindings[i], i, "input");
			if (!BufferOr)
			{
				return ERunSyncStatus::Fail;
			}

			// Stage the caller's input into the managed buffer the duplicate above aliases.
			if (!ModelInstanceHelpers::WriteToBuffer(*InputBindings[i].ManagedBuffer, InInputBindings[i].Data, InputBindings[i].LogicalSize, i))
			{
				return ERunSyncStatus::Fail;
			}

			InputTensorBuffers.Emplace(MoveTemp(*BufferOr));
		}

		TArray<litert::TensorBuffer> OutputTensorBuffers;
		OutputTensorBuffers.Reserve(InOutputBindings.Num());
		for (int32 i = 0; i < InOutputBindings.Num(); ++i)
		{
			litert::Expected<litert::TensorBuffer> BufferOr = ModelInstanceHelpers::AcquireBoundBuffer(OutputBindings[i], InOutputBindings[i], i, "output");
			if (!BufferOr)
			{
				return ERunSyncStatus::Fail;
			}
			OutputTensorBuffers.Emplace(MoveTemp(*BufferOr));
		}

		// Synchronous inference on the default signature.
		litert::Expected<void> RunOr = CompiledModel->Run(
			absl::MakeSpan(InputTensorBuffers.GetData(), InputTensorBuffers.Num()),
			absl::MakeSpan(OutputTensorBuffers.GetData(), OutputTensorBuffers.Num()));
		if (!RunOr)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "CompiledModel::Run failed: %hs", RunOr.Error().Message().c_str());
			return ERunSyncStatus::Fail;
		}

		// Copy results back into the caller's output buffers.
		for (int32 i = 0; i < InOutputBindings.Num(); ++i)
		{
			if (!ModelInstanceHelpers::ReadFromBuffer(*OutputBindings[i].ManagedBuffer, InOutputBindings[i].Data, OutputBindings[i].LogicalSize, i))
			{
				return ERunSyncStatus::Fail;
			}
		}

		return ERunSyncStatus::Ok;
	}

	template class TModelInstanceLiteRT<UE::NNE::IModelInstanceCPU>;
	template class TModelInstanceLiteRT<UE::NNE::IModelInstanceNPU>;

	FModelCpu::FModelCpu(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData)
		: Environment(InEnvironment)
		, SharedModelData(InSharedModelData)
	{
	}

	TSharedPtr<FModelCpu> FModelCpu::Make(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData)
	{
		return MakeShareable(new FModelCpu(InEnvironment, InSharedModelData));
	}

	TSharedPtr<UE::NNE::IModelInstanceCPU> FModelCpu::CreateModelInstanceCPU()
	{
		TSharedPtr<FModelInstanceCpu> Instance = FModelInstanceCpu::Make(Environment, SharedModelData);
		if (!Instance.IsValid())
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to create LiteRT CPU model instance.");
			return {};
		}
		return Instance;
	}

	FModelNpu::FModelNpu(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData)
		: Environment(InEnvironment)
		, SharedModelData(InSharedModelData)
	{
	}

	TSharedPtr<FModelNpu> FModelNpu::Make(TSharedRef<FLiteRTEnvironment> InEnvironment, TSharedRef<UE::NNE::FSharedModelData> InSharedModelData)
	{
		return MakeShareable(new FModelNpu(InEnvironment, InSharedModelData));
	}

	TSharedPtr<UE::NNE::IModelInstanceNPU> FModelNpu::CreateModelInstanceNPU()
	{
		TSharedPtr<FModelInstanceNpu> Instance = FModelInstanceNpu::Make(Environment, SharedModelData);
		if (!Instance.IsValid())
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to create LiteRT NPU model instance.");
			return {};
		}
		return Instance;
	}
} // namespace UE::NNERuntimeLiteRT::Private

#endif // WITH_NNE_RUNTIME_LITERT
