// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	D3D12Shaders.cpp: D3D shader RHI implementation.
=============================================================================*/

#include "D3D12Shaders.h"
#include "D3D12RHIPrivate.h"
#include "D3D12ExplicitPSDB.h"
#include "RHICoreShader.h"

// We don't store EntryPoint name in all shader types to avoid memory bloat.
// Use template specialization to define which shader types need this.
template <typename TShaderType>
constexpr bool CanReadEntryPoint(const TShaderType& InShader) { return false; }
template <typename TShaderType>
static void ReadEntryPoint(FBufferReader& InReader, TShaderType& OutShader) {}

// VS, MS and PS need to store EntryPoint for partial program state object creation.
#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
constexpr bool CanReadEntryPoint(const FD3D12PixelShader& InShader) { return true; }
static void ReadEntryPoint(FBufferReader& InReader, FD3D12PixelShader& OutShader) { InReader << OutShader.EntryPoint; }
constexpr bool CanReadEntryPoint(const FD3D12VertexShader& InShader) { return true; }
static void ReadEntryPoint(FBufferReader& InReader, FD3D12VertexShader& OutShader) { InReader << OutShader.EntryPoint; }
constexpr bool CanReadEntryPoint(const FD3D12MeshShader& InShader) { return true; }
static void ReadEntryPoint(FBufferReader& InReader, FD3D12MeshShader& OutShader) { InReader << OutShader.EntryPoint; }
#endif

template <typename TShaderType>
static inline bool ReadShaderOptionalData(FShaderCodeReader& InShaderCode, TShaderType& OutShader)
{
	const FShaderCodePackedResourceCounts* PackedResourceCounts = InShaderCode.FindOptionalData<FShaderCodePackedResourceCounts>();
	if (!PackedResourceCounts)
	{
		return false;
	}
	OutShader.ResourceCounts = *PackedResourceCounts;

#if RHI_INCLUDE_SHADER_DEBUG_DATA
	OutShader.Debug.ShaderName = InShaderCode.FindOptionalData(FShaderCodeName::Key);

	int32 UniformBufferTableSize = 0;
	const uint8* UniformBufferData = InShaderCode.FindOptionalDataAndSize(FShaderCodeUniformBuffers::Key, UniformBufferTableSize);
	if (UniformBufferData && UniformBufferTableSize > 0)
	{
		FBufferReader UBReader((void*)UniformBufferData, UniformBufferTableSize, false);
		TArray<FString> Names;
		UBReader << Names;
		check(OutShader.Debug.UniformBufferNames.Num() == 0);
		for (int32 Index = 0; Index < Names.Num(); ++Index)
		{
			OutShader.Debug.UniformBufferNames.Add(FName(*Names[Index]));
		}
	}
#endif

#if D3D12RHI_NEEDS_VENDOR_EXTENSIONS
	int32 VendorExtensionTableSize = 0;
	auto* VendorExtensionData = InShaderCode.FindOptionalDataAndSize(FShaderCodeVendorExtension::Key, VendorExtensionTableSize);
	if (VendorExtensionData && VendorExtensionTableSize > 0)
	{
		FBufferReader Ar((void*)VendorExtensionData, VendorExtensionTableSize, false);
		Ar << OutShader.VendorExtensions;

		// Reconstruct bIsOptional for NVIDIA extensions.
		for (FShaderCodeVendorExtension& Extension : OutShader.VendorExtensions)
		{
			if (Extension.VendorId == EGpuVendorId::Nvidia && Extension.Parameter.Type == EShaderParameterType::UAV)
			{
				Extension.bIsOptional = true;
			}
		}
	}
#endif

#if D3D12RHI_NEEDS_SHADER_FEATURE_CHECKS
	if (const FShaderCodeFeatures* CodeFeatures = InShaderCode.FindOptionalData<FShaderCodeFeatures>())
	{
		OutShader.Features = CodeFeatures->CodeFeatures;
	}
#endif

	int32 ShaderBindingLayoutSize = 0;
	auto* ShaderBindingLayoutData = InShaderCode.FindOptionalDataAndSize(FShaderCodeShaderResourceTableDataDesc::Key, ShaderBindingLayoutSize);
	if (ShaderBindingLayoutData && ShaderBindingLayoutSize > 0)
	{
		check(ShaderBindingLayoutSize == sizeof(OutShader.ShaderBindingLayoutHash));
		FBufferReader Ar((void*)ShaderBindingLayoutData, ShaderBindingLayoutSize, false);
		Ar << OutShader.ShaderBindingLayoutHash;
	}

	if (CanReadEntryPoint(OutShader))
	{
		int32 NameSize = 0;
		uint8 const* NameData = InShaderCode.FindOptionalDataAndSize(EShaderOptionalDataKey::EntryPoint, NameSize);
		if (NameData && NameSize > 0)
		{
			FBufferReader Reader((void*)NameData, NameSize, false);
			ReadEntryPoint(Reader, OutShader);
		}
	}

	UE::RHICore::SetupShaderCodeValidationData(&OutShader, InShaderCode);
	UE::RHICore::SetupShaderDiagnosticData(&OutShader, InShaderCode);

	return true;
}

static bool ValidateShaderIsUsable(FD3D12ShaderData* InShader, EShaderFrequency InFrequency)
{
#if D3D12RHI_NEEDS_SHADER_FEATURE_CHECKS
	if ((InFrequency == SF_Mesh || InFrequency == SF_Amplification) && !GRHISupportsMeshShadersTier0)
	{
		UE_LOGF(LogD3D12RHI, Log, "Trying to create Mesh or Amplication shader but RHI doesn't support MeshShaders");
		return false;
	}

	// When we're using the SM5 shader library plus raytracing, GRHISupportsWaveOperations is false because DXBC shaders can't do wave ops,
	// but RT shaders are compiled to DXIL and can use wave ops (HW support is guaranteed too).
	if (EnumHasAnyFlags(InShader->Features, EShaderCodeFeatures::WaveOps) && !GRHISupportsWaveOperations && !IsRayTracingShaderFrequency(InFrequency))
	{
		UE_LOGF(LogD3D12RHI, Log, "Trying to create shader with WaveOps but RHI doesn't support WaveOperations");
		return false;
	}

	if (EnumHasAnyFlags(InShader->Features, EShaderCodeFeatures::BindlessResources | EShaderCodeFeatures::BindlessSamplers))
	{
		if (!GRHIGlobals.bSupportsBindless)
		{
			UE_LOGF(LogD3D12RHI, Log, "Trying to create shader with bindless resources or samplers but RHI doesn't support Bindless");
			return false;
		}
	}

	if (InFrequency == SF_Pixel && EnumHasAnyFlags(InShader->Features, EShaderCodeFeatures::StencilRef) && !GRHISupportsStencilRefFromPixelShader)
	{
		UE_LOGF(LogD3D12RHI, Log, "Trying to create pixel shader with stencil ref but RHI doesn't support StencilRefFromPixelShader");
		return false;
	}

	if (EnumHasAnyFlags(InShader->Features, EShaderCodeFeatures::BarycentricsSemantic) && !GRHIGlobals.SupportsBarycentricsSemantic)
	{
		UE_LOGF(LogD3D12RHI, Log, "Trying to create shader with BarycentricsSemantic but RHI doesn't support BarycentricsSemantic");
		return false;
	}
#endif

#if D3D12RHI_NEEDS_VENDOR_EXTENSIONS
	// At the time that this code was added, we only have AMD, Nvidia and Intel extensions and GetRHIDeviceVendorId handles all these vendors.
	const EGpuVendorId CurrentVendorId = GetRHIDeviceVendorId();

	for (const FShaderCodeVendorExtension& Extension : InShader->VendorExtensions)
	{
		if (Extension.VendorId != CurrentVendorId)
		{
			if (Extension.bIsOptional)
			{
				continue;
			}

			return false;
		}
	}
#endif

	return true;
}

template <typename TShaderType>
bool InitShaderCommon(FShaderCodeReader& ShaderCode, int32 Offset, TShaderType* InShader)
{
	if (!ReadShaderOptionalData(ShaderCode, *InShader))
	{
		return false;
	}

	if (!ValidateShaderIsUsable(InShader, InShader->GetFrequency()))
	{
		return false;
	}

	// Copy the native shader data only, skipping any of our own headers.
	InShader->Code = ShaderCode.GetOffsetShaderCode(Offset);
	InShader->SetShaderBundleUsage(EnumHasAnyFlags(InShader->ResourceCounts.UsageFlags, EShaderResourceUsageFlags::ShaderBundle));

	return true;
}

template <typename TShaderType, typename LambdaType>
TShaderType* InitStandardShaderWithCustomSerialization(TShaderType* InShader, TArrayView<const uint8> InCode, const LambdaType& CustomSerializationLambda)
{
	FShaderCodeReader ShaderCode(InCode);

	FMemoryReaderView Ar(InCode, true);
	InShader->SerializeShaderResourceTable(Ar);

	int32 Offset = Ar.Tell();

	CustomSerializationLambda(Ar, InShader, Offset);

	if (!InitShaderCommon(ShaderCode, Offset, InShader))
	{
		InShader->AddRef();
		InShader->Release();
		return nullptr;
	}

	UE::RHICore::InitStaticUniformBufferSlots(InShader);

	return InShader;
}

template <typename TShaderType>
TShaderType* InitStandardShader(TShaderType* InShader, const FRHICreateShaderDesc& CreateShaderDesc)
{
#if D3D12RHI_USE_EXPLICIT_PSDBS
	if (CreateShaderDesc.Library != nullptr)
	{
		const EShaderPlatform Platform = CreateShaderDesc.Library->GetPlatform();
		InShader->bIsES31 = (Platform == SP_PCD3D_ES3_1 || Platform == SP_PCD3D_ES3_1_DXC);
	}
#endif
	auto CustomSerialization = [](FMemoryReaderView&, TShaderType*, int32&) {};
	return InitStandardShaderWithCustomSerialization<TShaderType>(InShader, CreateShaderDesc.Code, CustomSerialization);
}

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS

// Creates a vertex, mesh or pixel shader collection for the partial-program path, or returns null when the
// shader can't use it. Amplification shaders get no collection (see IsPartialProgramStateEligible).
// Variant selects the partial program variant (see ForEachPartialProgramVariant).
static TRefCountPtr<ID3D12StateObject> CreatePartialProgramStateObject(
	const FD3D12ShaderData& Shader,
	const TCHAR* ShaderName,
	EShaderFrequency Frequency,
	EShaderPipelineUsageFlags Variant,
	const FString& EntryPointName,
	FD3D12Adapter& Adapter,
	const FD3D12RootSignature* InRootSignature)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CreatePartialProgramStateObject);

	ID3D12Device9* Device9 = Adapter.GetD3DDevice9();
	check(Device9);
	check(InRootSignature);

	const bool bIsPreRaster = (Frequency == SF_Vertex || Frequency == SF_Mesh || Frequency == SF_Amplification);
	const bool bIsPixelShader = (Frequency == SF_Pixel);
	if (!bIsPreRaster && !bIsPixelShader)
	{
		// Only VS, MS, AS and PS support partial programs.
		return nullptr;
	}
	check(IsValidPartialProgramVariant(Frequency, Variant));

	if (bIsPixelShader && EnumHasAnyFlags(Shader.GetFeatures(), FShaderCodeFeatures::PartialProgramUnsupportedInputSemantics))
	{
		RecordUnsupportedPixelShaderPartialProgram();
		return nullptr;
	}

	const D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE ProgramType = bIsPreRaster
		? D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_PRERASTERIZATION_SHADER
		: D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_PIXEL_SHADER;
	const bool bIsMeshShader = (Frequency == SF_Mesh);
	if (EntryPointName.IsEmpty())
	{
		UE_LOGF(LogD3D12RHI, Warning,
			"CreatePartialProgramStateObject: No entry point name available -- shader was likely compiled without entry point storage. Falling back to classic path.");
		return nullptr;
	}

	const D3D12_SHADER_BYTECODE Bytecode = Shader.GetShaderBytecode();
	if (Bytecode.BytecodeLength == 0 || !Bytecode.pShaderBytecode)
	{
		return nullptr;
	}

	// Hash[0] is the DXBC checksum prefix, the same name hash offline ASD compiles use
	// (GetPartialProgramNameHash), so the collection matches the PSDB entry.
	const uint64 NameHash = Shader.GetBytecodeHash().Hash[0];
	wchar_t ProgramName[32];
	wchar_t ExportName[32];
	BuildPartialProgramName(ProgramName, NameHash, Variant);
	BuildPartialProgramExportName(ExportName, NameHash);

	// Build the collection's state subobjects in declaration order.
	static constexpr uint32 MaxSubobjects = 8;
	D3D12_STATE_SUBOBJECT Subobjects[MaxSubobjects];
	uint32 NumSubobjects = 0;

	D3D12_STATE_OBJECT_CONFIG SOConfig = {};
	SOConfig.Flags = D3D12_STATE_OBJECT_FLAG_ALLOW_LOCAL_DEPENDENCIES_ON_EXTERNAL_DEFINITIONS;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_STATE_OBJECT_CONFIG, &SOConfig };

	// Co-locate the root signature with the collection so it is available when the executable links.
	// the root sig is co-located with the program in the COLLECTION so the linker associates
	// it with the partial program at EXECUTABLE-link time. Without this, the EXECUTABLE's
	// top-level root sig does not flow into programs imported via EXISTING_COLLECTION on
	// (at least) AMD's preview driver, and DrawIndexedInstanced fails the D3D debug-layer
	// "PSO doesn't have a Root Signature set" check.
	D3D12_GLOBAL_ROOT_SIGNATURE GlobalRootSignature = { InRootSignature->GetRootSignature() };
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &GlobalRootSignature };

	// Rename the entry point to a unique export name (EX_<hash>).
	// The export name must differ from the partial program name (PP_<hash>) AND from any
	// symbol already defined inside the library (e.g. "Main") -- both share the state
	// object's symbol namespace.
	D3D12_DXIL_LIBRARY_DESC LibraryDesc = {};
	LibraryDesc.DXILLibrary = Bytecode;
	LibraryDesc.NumExports = 1;
	D3D12_EXPORT_DESC ExportDesc = {};
	ExportDesc.Name = ExportName;
	ExportDesc.ExportToRename = *EntryPointName;
	ExportDesc.Flags = D3D12_EXPORT_FLAG_NONE;
	LibraryDesc.pExports = &ExportDesc;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &LibraryDesc };

	// Partial graphics program descriptor; its referenced subobjects are filled in below.
	// ProgramName is PP_<hash>; pExports points to the renamed DXIL export EX_<hash>.
	D3D12_PARTIAL_GRAPHICS_PROGRAM_DESC PartialDesc = {};
	PartialDesc.ProgramName = ProgramName;
	PartialDesc.NumExports = 1;
	const wchar_t* ExportNamePtr = ExportName;
	PartialDesc.pExports = &ExportNamePtr;
	PartialDesc.ProgramType = ProgramType;
	PartialDesc.NumSubobjects = 0; // filled after type-specific subobject is added
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_PARTIAL_GRAPHICS_PROGRAM, &PartialDesc };

	// Add the fields for the selected partial-program type.
	D3D12_PRERASTERIZATION_SHADERS_PARTIAL_PROGRAM_FIELDS_DESC PreRasterFields = {};
	D3D12_PIXEL_SHADER_PARTIAL_PROGRAM_FIELDS_DESC PSFields = {};

	if (ProgramType == D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_PRERASTERIZATION_SHADER)
	{
		// If an input layout is provided, bake it in. Otherwise late-link it (deferred to PSO creation).
		// Mesh shaders have no input assembler; only VS collections late-link input layout.
		PreRasterFields.LateLinkInputLayoutSubobject = !bIsMeshShader;
		ApplyPreRasterPartialProgramVariant(PreRasterFields, Variant);
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_PRERASTERIZATION_SHADERS_PARTIAL_PROGRAM_FIELDS, &PreRasterFields };
	}
	else // PIXEL_SHADER
	{
		// Hardcode code-gen-affecting fields to defaults; IsPartialProgramStateEligible enforces
		// that non-default values fall back to the classic PSO path.
		PSFields.AlphaToCoverageEnable = false;
		PSFields.DualSourceBlendEnable = false;
		PSFields.LineRasterizationMode = D3D12_LINE_RASTERIZATION_MODE_ALIASED;
		PSFields.ForcedSampleCount     = 0;
		// Late-link everything else that varies between PSOs:
		PSFields.LateLinkRasterizerSubobject          = true;
		PSFields.LateLinkBlendSubobject               = true;
		PSFields.LateLinkSampleMaskSubobject          = true;
		PSFields.LateLinkSampleDescSubobject          = true;
		PSFields.LateLinkDepthStencilFormatSubobject  = true;
		PSFields.LateLinkRenderTargetFormatSubobject  = true;
		PSFields.LateLinkDepthStencilSubobject        = true;
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_PIXEL_SHADER_PARTIAL_PROGRAM_FIELDS, &PSFields };
	}

	// Build the array of sub-subobject pointers for the partial program desc.
	// Fields subobject is always present; topology and input layout added for VS pre-raster only.
	const D3D12_STATE_SUBOBJECT* PartialSubobjects[4] = {};
	uint32 NumPartialSubobjects = 0;

	PartialSubobjects[NumPartialSubobjects++] = &Subobjects[NumSubobjects - 1]; // fields subobject

	// Slot 4+ (VS pre-raster only): topology + optional input layout.
	// The spec requires topology for VS pre-raster partials ("Yes, excluding MS").
	// We only create VS partials for triangle topology; IsPartialProgramStateEligible enforces this.
	// MS shaders encode topology internally, so no subobject is needed there.
	D3D12_PRIMITIVE_TOPOLOGY_TYPE TopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	if (ProgramType == D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_PRERASTERIZATION_SHADER && !bIsMeshShader)
	{
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, &TopologyType };
		PartialSubobjects[NumPartialSubobjects++] = &Subobjects[NumSubobjects - 1]; // topology subobject
	}

	PartialDesc.NumSubobjects = NumPartialSubobjects;
	PartialDesc.ppSubobjects  = PartialSubobjects;

	ID3D12ShaderCacheSession1* const PSDBSession = GetExplicitPSDBSessionForShader(Adapter, &Shader);
#if D3D12RHI_USE_EXPLICIT_PSDBS
	const D3D12_SHADER_CACHE_SESSION_SUBOBJECT_DESC PSDBDesc = { PSDBSession, D3D12_SHADER_CACHE_SESSION_SUBOBJECT_FLAG_NONE };
	if (PSDBSession != nullptr)
	{
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_PSDB, &PSDBDesc };
	}
#endif // D3D12RHI_USE_EXPLICIT_PSDBS

	check(NumSubobjects <= MaxSubobjects);

	D3D12_STATE_OBJECT_DESC SODesc = {};
	SODesc.Type          = D3D12_STATE_OBJECT_TYPE_COLLECTION;
	SODesc.NumSubobjects = NumSubobjects;
	SODesc.pSubobjects   = Subobjects;

	TRefCountPtr<ID3D12StateObject> StateObject;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(D3D12::CreatePartialStateObject);

		const uint64 StartCycles = FPlatformTime::Cycles64();
		const HRESULT HR = Device9->CreateStateObject(&SODesc, IID_PPV_ARGS(StateObject.GetInitReference()));
		RecordPartialProgramCollection(ProgramName, ShaderName, Frequency, Variant, HR, FPlatformTime::Cycles64() - StartCycles);
		if (FAILED(HR))
		{
			UE_LOGF(LogD3D12RHI, Warning,
					"CreatePartialProgramStateObject failed for '%ls' (hr=0x%08X) -- PSOs using this shader will use the classic path",
					ProgramName, (uint32)HR);
			return nullptr;
		}

#if !UE_BUILD_SHIPPING
		StateObject->SetName(ProgramName);
#endif
	}

	NoteExplicitPSDBUse(&Shader, PSDBSession);

	return StateObject;
}

// Picks the static root signature the same way FD3D12Adapter::GetRootSignature does, but per shader (root constants
// or not). Offline ASD compiles use the same rule (BuildGraphicsShaderRootSignature) to produce matching programs.
const FD3D12RootSignature* GetPartialProgramRootSignature(const FD3D12Adapter& Adapter, const FD3D12ShaderData& Shader)
{
	if (GRHISupportsShaderRootConstants && Shader.UsesRootConstants())
	{
		return Adapter.GetStaticGraphicsWithConstantsRootSignature();
	}
	return Adapter.GetStaticGraphicsRootSignature();
}

static_assert((1u << ShaderPipelineUsageNumBits) <= 8, "FD3D12ShaderData::PartialProgramResolvedMask needs a bit per partial program variant");

// Creation runs under the shader's mutex and publishes the collection's slot through PartialProgramResolvedMask, so
// resolved slots are read without the lock.
ID3D12StateObject* GetOrCreatePartialStateObject(FD3D12ShaderData& Shader, EShaderFrequency Frequency, EShaderPipelineUsageFlags Variant)
{
	check(IsValidPartialProgramVariant(Frequency, Variant));

	// The variant slots and the entry point live on the frequency's shader class.
	TRefCountPtr<ID3D12StateObject>* Slot = &Shader.PartialStateObject;
	const TCHAR* ShaderName = nullptr;
	const FString* EntryPointName = nullptr;
	switch (Frequency)
	{
	case SF_Vertex:
	{
		FD3D12VertexShader& VertexShader = static_cast<FD3D12VertexShader&>(Shader);
		if (Variant != EShaderPipelineUsageFlags::None)
		{
			Slot = &VertexShader.PartialStateObjectVariants[static_cast<uint32>(Variant) - 1];
		}
		ShaderName = VertexShader.GetShaderName();
		EntryPointName = &VertexShader.EntryPoint;
		break;
	}
	case SF_Mesh:
	{
		FD3D12MeshShader& MeshShader = static_cast<FD3D12MeshShader&>(Shader);
		ShaderName = MeshShader.GetShaderName();
		EntryPointName = &MeshShader.EntryPoint;
		break;
	}
	case SF_Pixel:
	{
		FD3D12PixelShader& PixelShader = static_cast<FD3D12PixelShader&>(Shader);
		ShaderName = PixelShader.GetShaderName();
		EntryPointName = &PixelShader.EntryPoint;
		break;
	}
	default:
		checkNoEntry();
		return nullptr;
	}

	const uint8 VariantBit = static_cast<uint8>(1u << static_cast<uint32>(Variant));
	if (Shader.PartialProgramResolvedMask.load(std::memory_order_acquire) & VariantBit)
	{
		return Slot->GetReference();
	}

	UE::TUniqueLock Lock(Shader.PartialProgramMutex);
	if (Shader.PartialProgramResolvedMask.load(std::memory_order_relaxed) & VariantBit)
	{
		return Slot->GetReference();
	}

	// A variant is only built when the shader was compiled for it.
	if (!EnumHasAnyFlags(Variant, ~Shader.PipelineUsage))
	{
		FD3D12Adapter& Adapter = FD3D12DynamicRHI::GetD3DRHI()->GetAdapter();
		*Slot = CreatePartialProgramStateObject(Shader, ShaderName, Frequency, Variant, *EntryPointName, Adapter, GetPartialProgramRootSignature(Adapter, Shader));
	}
	Shader.PartialProgramResolvedMask.fetch_or(VariantBit, std::memory_order_release);
	return Slot->GetReference();
}

#endif // D3D12_SUPPORTS_PARTIAL_PROGRAMS

// Only shaders whose driver objects are built from the shader alone (compute PSOs, partial program collections)
// take their library's PSDB; graphics PSOs and linked programs use the default one.
static void SetPrecompiledShaderCache(FD3D12ShaderData& Shader, const FRHICreateShaderDesc& CreateShaderDesc)
{
#if D3D12RHI_USE_EXPLICIT_PSDBS
	if (CreateShaderDesc.Library != nullptr)
	{
		Shader.PrecompiledShaderCache = CreateShaderDesc.Library->GetPrecompiledShaderCache();
	}
#endif
}

FVertexShaderRHIRef FD3D12DynamicRHI::RHICreateVertexShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	FD3D12VertexShader* Shader = InitStandardShader(new FD3D12VertexShader(), CreateShaderDesc);
	if (Shader)
	{
		Shader->PipelineUsage = CreateShaderDesc.PipelineUsage;
		SetPrecompiledShaderCache(*Shader, CreateShaderDesc);
	}
	return Shader;
}

FMeshShaderRHIRef FD3D12DynamicRHI::RHICreateMeshShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	FD3D12MeshShader* Shader = InitStandardShader(new FD3D12MeshShader(), CreateShaderDesc);
	if (Shader)
	{
		Shader->PipelineUsage = CreateShaderDesc.PipelineUsage;
		SetPrecompiledShaderCache(*Shader, CreateShaderDesc);
	}
	return Shader;
}

FAmplificationShaderRHIRef FD3D12DynamicRHI::RHICreateAmplificationShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	return InitStandardShader(new FD3D12AmplificationShader(), CreateShaderDesc);
}

FPixelShaderRHIRef FD3D12DynamicRHI::RHICreatePixelShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	FD3D12PixelShader* Shader = InitStandardShader(new FD3D12PixelShader(), CreateShaderDesc);
	if (Shader)
	{
		Shader->PipelineUsage = CreateShaderDesc.PipelineUsage;
		SetPrecompiledShaderCache(*Shader, CreateShaderDesc);
	}
	return Shader;
}

FGeometryShaderRHIRef FD3D12DynamicRHI::RHICreateGeometryShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	return InitStandardShader(new FD3D12GeometryShader(), CreateShaderDesc);
}

FComputeShaderRHIRef FD3D12DynamicRHI::RHICreateComputeShader(const FRHICreateShaderDesc& CreateShaderDesc)
{
	FD3D12ComputeShader* Shader = InitStandardShader(new FD3D12ComputeShader(), CreateShaderDesc);
	if (Shader)
	{
		Shader->RootSignature = GetAdapter().GetRootSignature(Shader);
		Shader->SetNoDerivativeOps(EnumHasAnyFlags(Shader->ResourceCounts.UsageFlags, EShaderResourceUsageFlags::NoDerivativeOps));
		SetPrecompiledShaderCache(*Shader, CreateShaderDesc);
	}

	return Shader;
}

#if D3D12_RHI_RAYTRACING

FRayTracingShaderRHIRef FD3D12DynamicRHI::RHICreateRayTracingShader(const FRHICreateShaderDesc& CreateShaderDesc, EShaderFrequency ShaderFrequency)
{
	checkf(GRHISupportsRayTracing && GRHISupportsRayTracingShaders, TEXT("Tried to create RayTracing shader but RHI doesn't support it!"));

	auto CustomSerialization = [this, ShaderFrequency](FMemoryReaderView& Ar, FD3D12RayTracingShader* Shader, int32& Offset)
	{
		Ar << Shader->EntryPoint;
		Ar << Shader->AnyHitEntryPoint;
		Ar << Shader->IntersectionEntryPoint;
		Ar << Shader->RayTracingPayloadType;
		Ar << Shader->RayTracingPayloadSize;
	
		checkf(Shader->RayTracingPayloadType != 0, TEXT("Ray Tracing Shader must not have an empty payload type!"));
		checkf((FMath::CountBits(Shader->RayTracingPayloadType) == 1 && (ShaderFrequency == SF_RayHitGroup || ShaderFrequency == SF_RayMiss || ShaderFrequency == SF_RayCallable)) ||
			(FMath::CountBits(Shader->RayTracingPayloadType) >= 1 && (ShaderFrequency == SF_RayGen)),
			TEXT("Ray Tracing Shader has %d bits set, which is not the expected count for shader frequency %d"), FMath::CountBits(Shader->RayTracingPayloadType), int(ShaderFrequency)
		);

		Offset = Ar.Tell();

		int32 PrecompiledKey = 0;
		Ar << PrecompiledKey;
		if (PrecompiledKey == RayTracingPrecompiledPSOKey)
		{
			Offset += sizeof(PrecompiledKey); // Skip the precompiled PSO marker if it's present
			Shader->bPrecompiledPSO = true;
		}
	};

	FD3D12RayTracingShader* Shader = InitStandardShaderWithCustomSerialization(new FD3D12RayTracingShader(ShaderFrequency), CreateShaderDesc.Code, CustomSerialization);

	// Setup local root signature (RayGen only has global root signature)
	if (Shader && ShaderFrequency != SF_RayGen)
	{
		Shader->LocalRootSignature = GetAdapter().GetLocalRootSignature(Shader);
		Shader->LocalBindingDataSize = Shader->LocalRootSignature->GetTotalRootSignatureSizeInBytes();
	}

	return Shader;
}

#endif // D3D12_RHI_RAYTRACING

FShaderBundleRHIRef FD3D12DynamicRHI::RHICreateShaderBundle(const FShaderBundleCreateInfo& CreateInfo)
{
	FD3D12ShaderBundle* ShaderBundle = new FD3D12ShaderBundle(GetRHIDevice(0), CreateInfo);
	return ShaderBundle;
}

void FD3D12CommandContext::RHISetMultipleViewports(uint32 Count, const FViewportBounds* Data)
{
	// Structures are chosen to be directly mappable
	StateCache.SetViewports(Count, reinterpret_cast<const D3D12_VIEWPORT*>(Data));
}

FBoundShaderStateRHIRef FD3D12DynamicRHI::RHICreateBoundShaderState(
	FRHIVertexDeclaration* VertexDeclarationRHI,
	FRHIVertexShader* VertexShaderRHI,
	FRHIPixelShader* PixelShaderRHI,
	FRHIGeometryShader* GeometryShaderRHI
	)
{
	checkNoEntry();
	return nullptr;
}
