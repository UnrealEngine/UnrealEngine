// Copyright Epic Games, Inc. All Rights Reserved.

// Wrapper around the LiteRT (Google AI Edge) C API.
// - Only include THIS header from runtime code; do not include any litert/c/*.h header directly.
// - LiteRT exposes a pure C API; no inline-namespace mangling is required (unlike ORT).
// - The shared library (libLiteRt.dll on Win64, libLiteRt.so on Android) is loaded manually:
//
//      DllHandle = FPlatformProcess::GetDllHandle(*DllPath);
//      ::LiteRtRuntimeCApiStruct CApiTable {};
//      if (UE::NNELiteRT::PopulateRuntimeCApi(DllHandle, CApiTable))
//      {
//          // Inject CApiTable into a litert::Environment via
//          // EnvironmentOptions::Tag::kSystemRuntimeHandle = 23 — see runtime module.
//      }
//
// - This bundle vendors the curated set of LiteRT public C-API headers under ./litert/c/
//   per the SDK's litert_cc_sdk_hdrs.txt manifest. The 167-field
//   LiteRtRuntimeCApiStruct is declared in litert/c/internal/litert_runtime_c_api.h —
//   an SDK-internal header whose ABI guidance is append-only, but treat upgrades as
//   pinned and reviewed since the path lives under internal/. In v2.1.5, 165 of the
//   167 fields have matching DLL exports on Win64; the other 2 (Layout helpers) stay
//   nullptr — upstream-documented as non-exportable in litert_layout.h:62-66.
// - To upgrade the SDK: replace the headers under ./litert/, refresh build_config.h if
//   the template changed, regenerate libLiteRt.lib via Binaries/.../Win64/GenerateImportLib.bat,
//   and re-run a build. The per-field static_asserts in the BIND macro below surface
//   field renames, type changes, and removals; the end-of-table static_assert surfaces
//   append-only additions (the SDK's documented evolution path).

#pragma once

#include <type_traits>

#include "HAL/Platform.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogMacros.h"
#include "Templates/UnrealTemplate.h"   // STRUCT_OFFSET

DECLARE_LOG_CATEGORY_EXTERN(LogNNELiteRT, Log, All);

// Add the matching log-category definition to exactly one .cpp THAT INCLUDES THIS
// HEADER (any other .cpp only works while unity builds splice the declaration in):
//      DEFINE_LOG_CATEGORY(LogNNELiteRT);

THIRD_PARTY_INCLUDES_START
#include "litert/c/internal/litert_runtime_c_api.h"
// Public function-declaration headers — needed so the BIND macro's
// `decltype(&::ExportName)` resolves at compile time, which lets us assert
// that each field's function-pointer type exactly matches the C declaration.
// `litert_runtime_c_api.h` only pulls in the type-only headers; these add
// the function prototypes themselves. No link dependency — `decltype` is
// unevaluated, so the symbol just needs to be declared.
#include "litert/c/litert_compiled_model.h"
#include "litert/c/litert_environment.h"
#include "litert/c/litert_event.h"
#include "litert/c/litert_layout.h"
#include "litert/c/litert_model.h"
#include "litert/c/litert_options.h"
#include "litert/c/litert_tensor_buffer.h"
#include "litert/c/litert_tensor_buffer_requirements.h"
THIRD_PARTY_INCLUDES_END

namespace UE::NNELiteRT
{

// Trampolines installed by UE_NNELITERT_BIND_OPTIONAL when the named export is
// absent from the loaded libLiteRt. Reaching one of these at runtime means the
// wrapper invoked an export the resolver could not bind — a contract violation
// that crashes loudly with a diagnostic naming the export, rather than segfaulting
// on a nullptr function-pointer call. extern "C" matches the language linkage of
// the upstream C-API function pointer types so the macro's signature-equality
// static_assert accepts the address-of (MSVC accepts cross-linkage in is_same; the
// extern "C" wrapper makes the match unambiguous on stricter compilers).
namespace OptionalStubs
{
	extern "C"
	{
		inline LiteRtStatus AbsentStub_LiteRtGetNumLayoutElements(const ::LiteRtLayout* /*layout*/, size_t* /*num_elements*/)
		{
			UE_LOGF(LogNNELiteRT, Fatal, "OPTIONAL LiteRT export LiteRtGetNumLayoutElements was invoked but is not present in libLiteRt on this platform. The plugin should not reach this codepath.");
			return kLiteRtStatusErrorRuntimeFailure;
		}

		inline LiteRtStatus AbsentStub_LiteRtIsSameLayout(const ::LiteRtLayout* /*layout1*/, const ::LiteRtLayout* /*layout2*/, bool* /*result*/)
		{
			UE_LOGF(LogNNELiteRT, Fatal, "OPTIONAL LiteRT export LiteRtIsSameLayout was invoked but is not present in libLiteRt on this platform. The plugin should not reach this codepath.");
			return kLiteRtStatusErrorRuntimeFailure;
		}
	}
}

// Populate `Out` with function pointers resolved from `DllHandle`'s exports.
//
// Each UE_NNELITERT_BIND row maps a struct field (snake_case) to its C-API
// export name (PascalCase, LiteRt prefix). The list mirrors
// litert_runtime_c_api.h's declaration order so SDK upgrades are diff-friendly.
//
// `*OutResolved` and `*OutTotal` (when non-null) receive the resolution count
// for the milestone log line "LiteRT C-API resolved (N/M function pointers)".
// Both counters are incremented inside the BIND macros themselves, so they
// reflect the BIND list's coverage of the dispatch surface — not a struct
// shape assumption. `OutTotal` is the number of fields we attempted to resolve
// (the BIND list's length); `OutResolved` is the subset that returned a
// non-null pointer. Each BIND macro also static_asserts that the struct
// field's type is (a) a function pointer and (b) the same type as
// `&::ExportName`, so a future SDK reshape that renames an export, removes a
// field, or changes a field's signature turns into a build break at the
// offending BIND site.
//
// Rows use one of two macros:
//   UE_NNELITERT_BIND_REQUIRED — the export MUST resolve; failure logs an
//     Error to LogNNELiteRT, increments LocalUnresolvedRequired, and makes
//     this function return false (module init then refuses to register).
//   UE_NNELITERT_BIND_OPTIONAL — the export MAY be absent; on null resolution
//     a per-row `Stub` function is installed in the struct field so an
//     accidental wrapper call gives a UE_LOGF(Fatal) diagnostic naming the
//     export, rather than a nullptr function-pointer segfault. The third
//     macro argument is the stub; a static_assert verifies its signature
//     exactly matches the export's. Used for the two Layout fields absent
//     from libLiteRt on both Win64 AND Android (LiteRtGetNumLayoutElements,
//     LiteRtIsSameLayout) — upstream-documented as non-exportable in
//     litert_layout.h:62-66 (v2.1.5+ formalized this; v2.1.4 Android happened
//     to ship them anyway). The upstream wrapper doesn't invoke them on
//     paths the plugin currently exercises — stubs defend against future drift.
//
// Expected v2.1.5 N/M = 165/167 on Win64 AND Android (both lack the two
// OPTIONAL Layout exports per upstream's litert_layout.h:62-66 directive).
//
// Returns true iff every UE_NNELITERT_BIND_REQUIRED row resolved to a
// non-null pointer. UE_NNELITERT_BIND_OPTIONAL failures are tolerated and do
// not affect the return value. `Out` is zero-initialized internally so
// callers don't have to, and any SDK-added field not yet in the BIND list
// stays nullptr rather than holding caller stack garbage.
inline bool PopulateRuntimeCApi(void* DllHandle, ::LiteRtRuntimeCApiStruct& Out, int* OutResolved = nullptr, int* OutTotal = nullptr)
{
	// Zero-init so fields the BIND list doesn't cover stay nullptr (not stack
	// garbage from a non-value-initialized caller).
	Out = {};

	if (OutResolved != nullptr) { *OutResolved = 0; }
	if (OutTotal != nullptr) { *OutTotal = 0; }

	if (DllHandle == nullptr)
	{
		return false;
	}

	int LocalTotal = 0;
	int LocalResolved = 0;
	int LocalUnresolvedRequired = 0;

	// Per-field bind. Two static_asserts ensure (a) the struct field is a
	// pointer-to-function member and (b) its type exactly matches the named
	// C export's signature. Catches: field type changed, field removed, export
	// name typo, export name swapped with the wrong field. Avoids the void**
	// struct-walk; the final GetDllExport->function-pointer cast remains the
	// platform ABI boundary (as with any GetProcAddress/dlsym caller).
	#define UE_NNELITERT_BIND_REQUIRED(StructField, ExportName)                                        \
		do                                                                                             \
		{                                                                                              \
			using FieldType = decltype(Out.StructField);                                               \
			static_assert(                                                                             \
				std::is_pointer<FieldType>::value &&                                                   \
				std::is_function<std::remove_pointer_t<FieldType>>::value,                             \
				#StructField " must be a pointer-to-function struct member");                          \
			static_assert(                                                                             \
				std::is_same<FieldType, decltype(&::ExportName)>::value,                               \
				#StructField " type must exactly match " #ExportName);                                 \
			Out.StructField = reinterpret_cast<FieldType>(                                             \
				FPlatformProcess::GetDllExport(DllHandle, TEXT(#ExportName)));                         \
			++LocalTotal;                                                                              \
			if (Out.StructField != nullptr)                                                            \
			{                                                                                          \
				++LocalResolved;                                                                       \
			}                                                                                          \
			else                                                                                       \
			{                                                                                          \
				UE_LOGF(LogNNELiteRT, Error,                                                           \
					"Required LiteRT export not found in libLiteRt: %ls", TEXT(#ExportName));          \
				++LocalUnresolvedRequired;                                                             \
			}                                                                                          \
		} while (false)

	// Same type/signature checks as REQUIRED; a null DLL-export result is tolerated
	// but replaced with `Stub` so an accidental wrapper call hits a UE_LOGF(Fatal)
	// diagnostic naming the export, rather than a nullptr function-pointer segfault.
	// An additional static_assert verifies the stub's signature exactly matches the
	// export's. Use only for exports known absent on some target builds (e.g. the
	// two Layout fields absent from libLiteRt on both Win64 AND Android per
	// upstream's litert_layout.h:62-66 non-export directive) and that the plugin
	// does not invoke on those targets.
	#define UE_NNELITERT_BIND_OPTIONAL(StructField, ExportName, Stub)                                  \
		do                                                                                             \
		{                                                                                              \
			using FieldType = decltype(Out.StructField);                                               \
			static_assert(                                                                             \
				std::is_pointer<FieldType>::value &&                                                   \
				std::is_function<std::remove_pointer_t<FieldType>>::value,                             \
				#StructField " must be a pointer-to-function struct member");                          \
			static_assert(                                                                             \
				std::is_same<FieldType, decltype(&::ExportName)>::value,                               \
				#StructField " type must exactly match " #ExportName);                                 \
			static_assert(                                                                             \
				std::is_same<FieldType, decltype(&Stub)>::value,                                       \
				#Stub " signature must exactly match " #ExportName);                                   \
			Out.StructField = reinterpret_cast<FieldType>(                                             \
				FPlatformProcess::GetDllExport(DllHandle, TEXT(#ExportName)));                         \
			++LocalTotal;                                                                              \
			if (Out.StructField != nullptr) { ++LocalResolved; }                                       \
			else { Out.StructField = &Stub; }                                                          \
		} while (false)

	UE_NNELITERT_BIND_REQUIRED(litert_create_environment,                                 LiteRtCreateEnvironment);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_environment,                                LiteRtDestroyEnvironment);
	UE_NNELITERT_BIND_REQUIRED(litert_get_environment_options,                            LiteRtGetEnvironmentOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_add_environment_options,                            LiteRtAddEnvironmentOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_gpu_environment_create,                             LiteRtGpuEnvironmentCreate);
	UE_NNELITERT_BIND_REQUIRED(litert_environment_supports_cl_gl_interop,                 LiteRtEnvironmentSupportsClGlInterop);
	UE_NNELITERT_BIND_REQUIRED(litert_environment_supports_ahwb_cl_interop,               LiteRtEnvironmentSupportsAhwbClInterop);
	UE_NNELITERT_BIND_REQUIRED(litert_environment_supports_ahwb_gl_interop,               LiteRtEnvironmentSupportsAhwbGlInterop);
	UE_NNELITERT_BIND_REQUIRED(litert_environment_has_gpu_environment,                    LiteRtEnvironmentHasGpuEnvironment);
	UE_NNELITERT_BIND_REQUIRED(litert_get_environment_options_value,                      LiteRtGetEnvironmentOptionsValue);
	UE_NNELITERT_BIND_REQUIRED(litert_set_environment_options_value,                      LiteRtSetEnvironmentOptionsValue);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_name,                                    LiteRtGetTensorName);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_index,                                   LiteRtGetTensorIndex);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_type_id,                                 LiteRtGetTensorTypeId);
	UE_NNELITERT_BIND_REQUIRED(litert_get_unranked_tensor_type,                           LiteRtGetUnrankedTensorType);
	UE_NNELITERT_BIND_REQUIRED(litert_get_ranked_tensor_type,                             LiteRtGetRankedTensorType);
	UE_NNELITERT_BIND_REQUIRED(litert_get_quantization_type_id,                           LiteRtGetQuantizationTypeId);
	UE_NNELITERT_BIND_REQUIRED(litert_get_per_tensor_quantization,                        LiteRtGetPerTensorQuantization);
	UE_NNELITERT_BIND_REQUIRED(litert_get_per_channel_quantization,                       LiteRtGetPerChannelQuantization);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_tensor_uses,                                LiteRtGetNumTensorUses);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_use,                                     LiteRtGetTensorUse);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_defining_op,                             LiteRtGetTensorDefiningOp);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_weights,                                 LiteRtGetTensorWeights);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_subgraph_inputs,                            LiteRtGetNumSubgraphInputs);
	UE_NNELITERT_BIND_REQUIRED(litert_get_subgraph_input,                                 LiteRtGetSubgraphInput);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_subgraph_outputs,                           LiteRtGetNumSubgraphOutputs);
	UE_NNELITERT_BIND_REQUIRED(litert_get_subgraph_output,                                LiteRtGetSubgraphOutput);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_subgraph_ops,                               LiteRtGetNumSubgraphOps);
	UE_NNELITERT_BIND_REQUIRED(litert_get_subgraph_op,                                    LiteRtGetSubgraphOp);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_key,                                  LiteRtGetSignatureKey);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_subgraph,                             LiteRtGetSignatureSubgraph);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_signature_inputs,                           LiteRtGetNumSignatureInputs);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_input_name,                           LiteRtGetSignatureInputName);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_input_tensor,                         LiteRtGetSignatureInputTensor);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_input_tensor_by_index,                LiteRtGetSignatureInputTensorByIndex);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_signature_outputs,                          LiteRtGetNumSignatureOutputs);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_output_name,                          LiteRtGetSignatureOutputName);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_output_tensor,                        LiteRtGetSignatureOutputTensor);
	UE_NNELITERT_BIND_REQUIRED(litert_get_signature_output_tensor_by_index,               LiteRtGetSignatureOutputTensorByIndex);
	UE_NNELITERT_BIND_REQUIRED(litert_create_model_from_file,                             LiteRtCreateModelFromFile);
	UE_NNELITERT_BIND_REQUIRED(litert_create_model_from_buffer,                           LiteRtCreateModelFromBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_get_model_metadata,                                 LiteRtGetModelMetadata);
	UE_NNELITERT_BIND_REQUIRED(litert_add_model_metadata,                                 LiteRtAddModelMetadata);
	UE_NNELITERT_BIND_REQUIRED(litert_get_main_model_subgraph_index,                      LiteRtGetMainModelSubgraphIndex);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_model_subgraphs,                            LiteRtGetNumModelSubgraphs);
	UE_NNELITERT_BIND_REQUIRED(litert_get_model_subgraph,                                 LiteRtGetModelSubgraph);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_model_signatures,                           LiteRtGetNumModelSignatures);
	UE_NNELITERT_BIND_REQUIRED(litert_get_model_signature,                                LiteRtGetModelSignature);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_model,                                      LiteRtDestroyModel);
	UE_NNELITERT_BIND_REQUIRED(litert_push_op,                                            LiteRtPushOp);
	UE_NNELITERT_BIND_REQUIRED(litert_serialize_model_with_signatures,                    LiteRtSerializeModelWithSignatures);
	UE_NNELITERT_BIND_REQUIRED(litert_serialize_model,                                    LiteRtSerializeModel);
	UE_NNELITERT_BIND_REQUIRED(litert_create_compiled_model,                              LiteRtCreateCompiledModel);
	UE_NNELITERT_BIND_REQUIRED(litert_get_compiled_model_input_buffer_requirements,       LiteRtGetCompiledModelInputBufferRequirements);
	UE_NNELITERT_BIND_REQUIRED(litert_get_compiled_model_output_buffer_requirements,      LiteRtGetCompiledModelOutputBufferRequirements);
	UE_NNELITERT_BIND_REQUIRED(litert_get_compiled_model_input_tensor_layout,             LiteRtGetCompiledModelInputTensorLayout);
	UE_NNELITERT_BIND_REQUIRED(litert_get_compiled_model_output_tensor_layouts,           LiteRtGetCompiledModelOutputTensorLayouts);
	UE_NNELITERT_BIND_REQUIRED(litert_get_compiled_model_environment,                     LiteRtGetCompiledModelEnvironment);
	UE_NNELITERT_BIND_REQUIRED(litert_run_compiled_model,                                 LiteRtRunCompiledModel);
	UE_NNELITERT_BIND_REQUIRED(litert_run_compiled_model_with_options,                    LiteRtRunCompiledModelWithOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_run_compiled_model_async,                           LiteRtRunCompiledModelAsync);
	UE_NNELITERT_BIND_REQUIRED(litert_run_compiled_model_async_with_options,              LiteRtRunCompiledModelAsyncWithOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_set_compiled_model_cancellation_function,           LiteRtSetCompiledModelCancellationFunction);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_compiled_model,                             LiteRtDestroyCompiledModel);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_start_metrics_collection,            LiteRtCompiledModelStartMetricsCollection);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_stop_metrics_collection,             LiteRtCompiledModelStopMetricsCollection);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_is_fully_accelerated,                LiteRtCompiledModelIsFullyAccelerated);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_get_profiler,                        LiteRtCompiledModelGetProfiler);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_resize_input_tensor,                 LiteRtCompiledModelResizeInputTensor);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_resize_input_tensor_non_strict,      LiteRtCompiledModelResizeInputTensorNonStrict);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_set_dispatch_annotation,             LiteRtCompiledModelSetDispatchAnnotation);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_get_dispatch_annotation,             LiteRtCompiledModelGetDispatchAnnotation);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_remove_dispatch_annotation,          LiteRtCompiledModelRemoveDispatchAnnotation);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_report_error,                        LiteRtCompiledModelReportError);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_clear_errors,                        LiteRtCompiledModelClearErrors);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_get_error_messages,                  LiteRtCompiledModelGetErrorMessages);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_requirements,                  LiteRtCreateTensorBufferRequirements);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_requirements_with_alignment,   LiteRtCreateTensorBufferRequirementsWithAlignment);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_tensor_buffer_requirements_supported_buffer_types, LiteRtGetNumTensorBufferRequirementsSupportedBufferTypes);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_requirements_supported_tensor_buffer_type, LiteRtGetTensorBufferRequirementsSupportedTensorBufferType);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_requirements_buffer_size,         LiteRtGetTensorBufferRequirementsBufferSize);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_requirements_strides,             LiteRtGetTensorBufferRequirementsStrides);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_requirements_alignment,           LiteRtGetTensorBufferRequirementsAlignment);
	UE_NNELITERT_BIND_REQUIRED(litert_join_tensor_buffer_requirements,                    LiteRtJoinTensorBufferRequirements);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_tensor_buffer_requirements,                 LiteRtDestroyTensorBufferRequirements);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_host_memory,              LiteRtCreateTensorBufferFromHostMemory);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_host_memory,                      LiteRtGetTensorBufferHostMemory);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_ahwb,                     LiteRtCreateTensorBufferFromAhwb);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_ahwb,                             LiteRtGetTensorBufferAhwb);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_ion_buffer,               LiteRtCreateTensorBufferFromIonBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_ion_buffer,                       LiteRtGetTensorBufferIonBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_dma_buf_buffer,           LiteRtCreateTensorBufferFromDmaBufBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_dma_buf_buffer,                   LiteRtGetTensorBufferDmaBufBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_fast_rpc_buffer,          LiteRtCreateTensorBufferFromFastRpcBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_fast_rpc_buffer,                  LiteRtGetTensorBufferFastRpcBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_opencl_memory,            LiteRtCreateTensorBufferFromOpenClMemory);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_opencl_memory,                    LiteRtGetTensorBufferOpenClMemory);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_custom_tensor_buffer_handle,      LiteRtGetTensorBufferCustomTensorBufferHandle);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_gl_buffer,                LiteRtCreateTensorBufferFromGlBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_gl_buffer,                        LiteRtGetTensorBufferGlBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_gl_texture,               LiteRtCreateTensorBufferFromGlTexture);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_gl_texture,                       LiteRtGetTensorBufferGlTexture);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_web_gpu_buffer,           LiteRtCreateTensorBufferFromWebGpuBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_web_gpu_buffer,                   LiteRtGetTensorBufferWebGpuBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_web_gpu_texture,          LiteRtCreateTensorBufferFromWebGpuTexture);
	UE_NNELITERT_BIND_REQUIRED(litert_create_tensor_buffer_from_metal_memory,             LiteRtCreateTensorBufferFromMetalMemory);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_metal_memory,                     LiteRtGetTensorBufferMetalMemory);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_vulkan_memory,                    LiteRtGetTensorBufferVulkanMemory);
	UE_NNELITERT_BIND_REQUIRED(litert_create_managed_tensor_buffer,                       LiteRtCreateManagedTensorBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_create_managed_tensor_buffer_from_requirements,     LiteRtCreateManagedTensorBufferFromRequirements);
	UE_NNELITERT_BIND_REQUIRED(litert_duplicate_tensor_buffer,                            LiteRtDuplicateTensorBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_type,                             LiteRtGetTensorBufferType);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_tensor_type,                      LiteRtGetTensorBufferTensorType);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_size,                             LiteRtGetTensorBufferSize);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_packed_size,                      LiteRtGetTensorBufferPackedSize);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_offset,                           LiteRtGetTensorBufferOffset);
	UE_NNELITERT_BIND_REQUIRED(litert_has_tensor_buffer_event,                            LiteRtHasTensorBufferEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_get_tensor_buffer_event,                            LiteRtGetTensorBufferEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_set_tensor_buffer_event,                            LiteRtSetTensorBufferEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_clear_tensor_buffer_event,                          LiteRtClearTensorBufferEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_lock_tensor_buffer,                                 LiteRtLockTensorBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_unlock_tensor_buffer,                               LiteRtUnlockTensorBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_clear_tensor_buffer,                                LiteRtClearTensorBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_tensor_buffer,                              LiteRtDestroyTensorBuffer);
	UE_NNELITERT_BIND_REQUIRED(litert_create_event_from_sync_fence_fd,                    LiteRtCreateEventFromSyncFenceFd);
	UE_NNELITERT_BIND_REQUIRED(litert_create_event_from_opencl_event,                     LiteRtCreateEventFromOpenClEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_create_event_from_egl_sync_fence,                   LiteRtCreateEventFromEglSyncFence);
	UE_NNELITERT_BIND_REQUIRED(litert_create_managed_event,                               LiteRtCreateManagedEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_set_custom_event,                                   LiteRtSetCustomEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_get_event_event_type,                               LiteRtGetEventEventType);
	UE_NNELITERT_BIND_REQUIRED(litert_get_event_sync_fence_fd,                            LiteRtGetEventSyncFenceFd);
	UE_NNELITERT_BIND_REQUIRED(litert_get_event_opencl_event,                             LiteRtGetEventOpenClEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_get_event_egl_sync,                                 LiteRtGetEventEglSync);
	UE_NNELITERT_BIND_REQUIRED(litert_get_event_custom_native_event,                      LiteRtGetEventCustomNativeEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_wait_event,                                         LiteRtWaitEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_signal_event,                                       LiteRtSignalEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_is_event_signaled,                                  LiteRtIsEventSignaled);
	UE_NNELITERT_BIND_REQUIRED(litert_dup_fd_event,                                       LiteRtDupFdEvent);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_event,                                      LiteRtDestroyEvent);
	// OPTIONAL: both absent from libLiteRt on Win64 AND Android per upstream's
	// litert_layout.h:62-66 ("non-opaque type ... should NOT be exported from
	// the dynamic C API library"). Verified via pefile (Win64) + llvm-nm (Android)
	// against v2.1.5 binaries 2026-05-19. Upstream wrapper doesn't invoke them
	// on paths the plugin exercises; the stubs Fatal-log on accidental call.
	UE_NNELITERT_BIND_OPTIONAL(litert_get_num_layout_elements,                            LiteRtGetNumLayoutElements, OptionalStubs::AbsentStub_LiteRtGetNumLayoutElements);
	UE_NNELITERT_BIND_OPTIONAL(litert_is_same_layout,                                     LiteRtIsSameLayout,          OptionalStubs::AbsentStub_LiteRtIsSameLayout);
	UE_NNELITERT_BIND_REQUIRED(litert_create_metrics,                                     LiteRtCreateMetrics);
	UE_NNELITERT_BIND_REQUIRED(litert_get_num_metrics,                                    LiteRtGetNumMetrics);
	UE_NNELITERT_BIND_REQUIRED(litert_get_metric,                                         LiteRtGetMetric);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_metrics,                                    LiteRtDestroyMetrics);
	UE_NNELITERT_BIND_REQUIRED(litert_create_opaque_options,                              LiteRtCreateOpaqueOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_opaque_options,                             LiteRtDestroyOpaqueOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_get_opaque_options_identifier,                      LiteRtGetOpaqueOptionsIdentifier);
	UE_NNELITERT_BIND_REQUIRED(litert_get_opaque_options_data,                            LiteRtGetOpaqueOptionsData);
	UE_NNELITERT_BIND_REQUIRED(litert_find_opaque_options_data,                           LiteRtFindOpaqueOptionsData);
	UE_NNELITERT_BIND_REQUIRED(litert_get_next_opaque_options,                            LiteRtGetNextOpaqueOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_append_opaque_options,                              LiteRtAppendOpaqueOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_pop_opaque_options,                                 LiteRtPopOpaqueOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_set_opaque_options_hash,                            LiteRtSetOpaqueOptionsHash);
	UE_NNELITERT_BIND_REQUIRED(litert_get_opaque_options_hash,                            LiteRtGetOpaqueOptionsHash);
	UE_NNELITERT_BIND_REQUIRED(litert_create_options,                                     LiteRtCreateOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_destroy_options,                                    LiteRtDestroyOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_set_options_hardware_accelerators,                  LiteRtSetOptionsHardwareAccelerators);
	UE_NNELITERT_BIND_REQUIRED(litert_get_options_hardware_accelerators,                  LiteRtGetOptionsHardwareAccelerators);
	UE_NNELITERT_BIND_REQUIRED(litert_add_opaque_options,                                 LiteRtAddOpaqueOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_get_opaque_options,                                 LiteRtGetOpaqueOptions);
	UE_NNELITERT_BIND_REQUIRED(litert_add_custom_op_kernel_option,                        LiteRtAddCustomOpKernelOption);
	UE_NNELITERT_BIND_REQUIRED(litert_add_external_tensor_binding,                        LiteRtAddExternalTensorBinding);
	UE_NNELITERT_BIND_REQUIRED(litert_compiled_model_set_scheduling_info,                 LiteRtCompiledModelSetSchedulingInfo);
	UE_NNELITERT_BIND_REQUIRED(litert_run_compiled_model_with_scheduling_info,            LiteRtRunCompiledModelWithSchedulingInfo);
	UE_NNELITERT_BIND_REQUIRED(litert_run_compiled_model_async_with_scheduling_info,      LiteRtRunCompiledModelAsyncWithSchedulingInfo);
	// v2.1.5 SDK addition (appended end-of-struct in litert_runtime_c_api.h).
	UE_NNELITERT_BIND_REQUIRED(litert_environment_supports_fp16,                          LiteRtEnvironmentSupportsFP16);

	#undef UE_NNELITERT_BIND_REQUIRED
	#undef UE_NNELITERT_BIND_OPTIONAL

	// End-of-table tripwire: catches the documented append-only SDK evolution
	// path. If a future SDK release adds fields after the last currently-known
	// row, sizeof(struct) grows beyond `STRUCT_OFFSET(last_field) + sizeof(last_field)`
	// and the assertion fires. Combined with the per-field type-match check inside
	// the BIND macro (which catches reorders/type-changes), this gives compile-
	// time coverage for the most common SDK churn shapes.
	static_assert(
		STRUCT_OFFSET(::LiteRtRuntimeCApiStruct, litert_environment_supports_fp16)
			+ sizeof(::LiteRtRuntimeCApiStruct::litert_environment_supports_fp16)
			== sizeof(::LiteRtRuntimeCApiStruct),
		"LiteRtRuntimeCApiStruct has fields after the last known binding "
		"(litert_environment_supports_fp16) -- SDK upgrade? "
		"Add the new BIND rows and update this end-of-table reference.");

	if (OutTotal != nullptr) { *OutTotal = LocalTotal; }
	if (OutResolved != nullptr) { *OutResolved = LocalResolved; }

	// Success iff every UE_NNELITERT_BIND_REQUIRED row resolved. Each missing
	// required symbol was already logged at Error inside the BIND macro;
	// returning false here causes FNNERuntimeLiteRTModule::StartupModule to
	// refuse runtime registration so consumers see a clean "no LiteRT runtime"
	// rather than a deferred crash on first use.
	return LocalUnresolvedRequired == 0;
}

} // namespace UE::NNELiteRT
