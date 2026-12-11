// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Implementation of D3D12 Pipelinestate related functions

//-----------------------------------------------------------------------------
//	Include Files
//-----------------------------------------------------------------------------
#include "WindowsD3D12PipelineState.h"
#include "D3D12RHIPrivate.h"
#include "D3D12ExplicitPSDB.h"
#include "D3D12NvidiaExtensions.h"
#include "Misc/ScopeRWLock.h"
#include "Stats/StatsMisc.h"
#include "d3dcompiler.h"

// UE-65533
// Using asynchronous PSO creation to preload the PSO cache significantly speeds up startup.
// An crash bug of low repro rate currently prevents us from using this feature, so as a workaround PSOs are created synchronously.
// The effect of this bug is that a previously verified valid PSO has been overwritten/deleted or otherwise corrupted by the time it is
// first accessed. The root cause of this problem has not be established. The symptom is a crash in GetPipelineState() where the corrupt
// PSO is copied over from the async worker but the memory has been wiped and the v-table pointer is garbage, causing AddRef() to crash.
#ifndef D3D12RHI_USE_ASYNC_PRELOAD
#define D3D12RHI_USE_ASYNC_PRELOAD 0
#endif

#ifndef D3D12RHI_USE_D3DDISASSEMBLE
#define D3D12RHI_USE_D3DDISASSEMBLE 1
#endif

// PSO creation timings and partial-program counters are development diagnostics.
#define D3D12_PSO_CREATION_STATS (!(UE_BUILD_SHIPPING || UE_BUILD_TEST))
#define D3D12_PARTIAL_PROGRAM_STATS (D3D12_SUPPORTS_PARTIAL_PROGRAMS && D3D12_PSO_CREATION_STATS)

// D3D12RHI PSO file cache doesn't work anymore. Use FPipelineFileCacheManager instead
static TAutoConsoleVariable<int32> CVarPipelineStateDiskCache(
	TEXT("D3D12.PSO.DiskCache"),
	0,
	TEXT("Enables a disk cache for Pipeline State Objects (PSOs).\n")
	TEXT("PSO descs are cached to disk so subsequent runs can create PSOs at load-time instead of at run-time.\n")
	TEXT("This cache contains data that is independent of hardware, driver, or machine that it was created on. It can be distributed with shipping content.\n")
	TEXT("0 to disable the pipeline state disk cache\n")
	TEXT("1 to enable the pipeline state disk cache (default)\n"),
	ECVF_ReadOnly);

static TAutoConsoleVariable<int32> CVarDriverOptimizedPipelineStateDiskCache(
	TEXT("D3D12.PSO.DriverOptimizedDiskCache"),
	0,
	TEXT("Enables a disk cache for driver-optimized Pipeline State Objects (PSOs).\n")
	TEXT("PSO descs are cached to disk so subsequent runs can create PSOs at load-time instead of at run-time.\n")
	TEXT("This cache contains data specific to the hardware, driver, and machine that it was created on.\n")
	TEXT("0 to disable the driver-optimized pipeline state disk cache\n")
	TEXT("1 to enable the driver-optimized pipeline state disk cache\n"),
	ECVF_ReadOnly);

FD3D12_GRAPHICS_PIPELINE_STATE_STREAM FD3D12_GRAPHICS_PIPELINE_STATE_DESC::PipelineStateStream() const
{
	FD3D12_GRAPHICS_PIPELINE_STATE_STREAM Stream = {};
	check(this->Flags == D3D12_PIPELINE_STATE_FLAG_NONE);	//Stream.Flags = this->Flags;
	Stream.NodeMask = this->NodeMask;
	Stream.pRootSignature = this->pRootSignature;
	Stream.InputLayout = this->InputLayout;
	Stream.IBStripCutValue = this->IBStripCutValue;
	Stream.PrimitiveTopologyType = this->PrimitiveTopologyType;
	Stream.VS = this->VS;
	Stream.GS = this->GS;
	Stream.PS = this->PS;
	Stream.BlendState = CD3DX12_BLEND_DESC(this->BlendState);
	Stream.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC1(this->DepthStencilState);
	Stream.DSVFormat = this->DSVFormat;
	Stream.RasterizerState = CD3DX12_RASTERIZER_DESC(this->RasterizerState);
	Stream.RTVFormats = this->RTFormatArray;
	Stream.SampleDesc = this->SampleDesc;
	Stream.SampleMask = this->SampleMask;
	Stream.CachedPSO = this->CachedPSO;
	return Stream;
}

#if PLATFORM_SUPPORTS_MESH_SHADERS
FD3D12_MESH_PIPELINE_STATE_STREAM FD3D12_GRAPHICS_PIPELINE_STATE_DESC::MeshPipelineStateStream() const
{
	FD3D12_MESH_PIPELINE_STATE_STREAM Stream{};
	check(this->Flags == D3D12_PIPELINE_STATE_FLAG_NONE);	//Stream.Flags = this->Flags;
	Stream.NodeMask = this->NodeMask;
	Stream.pRootSignature = this->pRootSignature;
	Stream.PrimitiveTopologyType = this->PrimitiveTopologyType;
	Stream.MS = this->MS;
	Stream.AS = this->AS;
	Stream.PS = this->PS;
	Stream.BlendState = CD3DX12_BLEND_DESC(this->BlendState);
	Stream.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC1(this->DepthStencilState);
	Stream.DSVFormat = this->DSVFormat;
	Stream.RasterizerState = CD3DX12_RASTERIZER_DESC(this->RasterizerState);
	Stream.RTVFormats = this->RTFormatArray;
	Stream.SampleDesc = this->SampleDesc;
	Stream.SampleMask = this->SampleMask;
	Stream.CachedPSO = this->CachedPSO;
	return Stream;
}
#endif // PLATFORM_SUPPORTS_MESH_SHADERS

FD3D12_COMPUTE_PIPELINE_STATE_STREAM FD3D12_COMPUTE_PIPELINE_STATE_DESC::PipelineStateStream() const
{
	FD3D12_COMPUTE_PIPELINE_STATE_STREAM Stream = {};
	check(this->Flags == D3D12_PIPELINE_STATE_FLAG_NONE);	//Stream.Flags = this->Flags;
	Stream.NodeMask = this->NodeMask;
	Stream.pRootSignature = this->pRootSignature;
	Stream.CS = this->CS;
	Stream.CachedPSO = this->CachedPSO;
	return Stream;
}

void SaveByteCode(D3D12_SHADER_BYTECODE& ByteCode)
{
	if (ByteCode.pShaderBytecode)
	{
		void* NewBytes = FMemory::Malloc(ByteCode.BytecodeLength);
		FMemory::Memcpy(NewBytes, ByteCode.pShaderBytecode, ByteCode.BytecodeLength);
		ByteCode.pShaderBytecode = NewBytes;
	}
}

void ComputePipelineCreationArgs_POD::Destroy()
{
	FMemory::Free((void*)Desc.Desc.CS.pShaderBytecode);
}

void GraphicsPipelineCreationArgs_POD::Destroy()
{
	FMemory::Free((void*)Desc.Desc.VS.pShaderBytecode);
	FMemory::Free((void*)Desc.Desc.MS.pShaderBytecode);
	FMemory::Free((void*)Desc.Desc.AS.pShaderBytecode);
	FMemory::Free((void*)Desc.Desc.PS.pShaderBytecode);
	FMemory::Free((void*)Desc.Desc.GS.pShaderBytecode);
}

void FD3D12PipelineStateCache::OnPSOCreated(FD3D12PipelineState* PipelineState, const FD3D12LowLevelGraphicsPipelineStateDesc& Desc)
{
	const bool bAsync = /*!Desc.bFromPSOFileCache*/ false; // FORT-243931 - For now we need conclusive results of PSO creation success/failure synchronously to avoid PSO crashes

	// Actually create the PSO.
	GraphicsPipelineCreationArgs Args(&Desc, PipelineLibrary.GetReference());
	if (bAsync)
	{
		PipelineState->CreateAsync(Args);
	}
	else
	{
		PipelineState->Create(Args);
	}

	// Save this PSO to disk cache.
	if (!DiskCaches[PSO_CACHE_GRAPHICS].IsInErrorState())
	{
		FRWScopeLock Lock(DiskCachesCS, SLT_Write);
		AddToDiskCache(Desc, PipelineState);
	}
}

void FD3D12PipelineStateCache::OnPSOCreated(FD3D12PipelineState* PipelineState, const FD3D12ComputePipelineStateDesc& Desc)
{
	const bool bAsync = false;

	// Actually create the PSO.
	ComputePipelineCreationArgs Args(&Desc, PipelineLibrary.GetReference());
	if (bAsync)
	{
		PipelineState->CreateAsync(Args);
	}
	else
	{
		PipelineState->Create(Args);
	}

	// Save this PSO to disk cache.
	if (!DiskCaches[PSO_CACHE_COMPUTE].IsInErrorState())
	{
		FRWScopeLock Lock(DiskCachesCS, SLT_Write);
		AddToDiskCache(Desc, PipelineState);
	}
}

void FD3D12PipelineStateCache::RebuildFromDiskCache()
{
	FRWScopeLock Lock(DiskCachesCS, SLT_Write);

	if (IsInErrorState())
	{
		// TODO: Make sure we clear the disk caches that are in error.
		return;
	}
	// The only time shader code is ever read back is on debug builds
	// when it checks for hash collisions in the PSO map. Therefore
	// there is no point backing the memory on release.
#if UE_BUILD_DEBUG
	static const bool bBackShadersWithSystemMemory = true;
#else
	static const bool bBackShadersWithSystemMemory = false;
#endif

	DiskCaches[PSO_CACHE_GRAPHICS].Reset(FDiskCacheInterface::RESET_TO_FIRST_OBJECT);
	DiskCaches[PSO_CACHE_COMPUTE].Reset(FDiskCacheInterface::RESET_TO_FIRST_OBJECT);
	DiskBinaryCache.Reset(FDiskCacheInterface::RESET_TO_AFTER_LAST_OBJECT); // Reset this one to the end as we always append

	FD3D12Adapter* Adapter = GetParentAdapter();

	const uint32 NumGraphicsPSOs = DiskCaches[PSO_CACHE_GRAPHICS].GetNumPSOs();
	UE_LOGF(LogD3D12RHI, Log, "Reading %u Graphics PSO(s) from the disk cache.", NumGraphicsPSOs);
	for (uint32 i = 0; i < NumGraphicsPSOs; i++)
	{
		FD3D12LowLevelGraphicsPipelineStateDesc* Desc = nullptr;
		DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&Desc, sizeof(*Desc));
		FD3D12_GRAPHICS_PIPELINE_STATE_DESC* PSODesc = &Desc->Desc;

		Desc->pRootSignature = nullptr;
		SIZE_T* RSBlobLength = nullptr;
		DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&RSBlobLength, sizeof(*RSBlobLength));
		if (RSBlobLength && *RSBlobLength > 0)
		{
			FD3D12QuantizedBoundShaderState* QBSS = nullptr;
			DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&QBSS, sizeof(*QBSS));
			
			FD3D12RootSignatureManager* const RootSignatureManager = GetParentAdapter()->GetRootSignatureManager();
			FD3D12RootSignature* const RootSignature = RootSignatureManager->GetRootSignature(*QBSS);
			PSODesc->pRootSignature = RootSignature->GetRootSignature();
			check(PSODesc->pRootSignature);
		}
		if (PSODesc->InputLayout.NumElements)
		{
			DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&PSODesc->InputLayout.pInputElementDescs, PSODesc->InputLayout.NumElements * sizeof(D3D12_INPUT_ELEMENT_DESC), true);
			for (uint32 j = 0; j < PSODesc->InputLayout.NumElements; j++)
			{
				// Get the Semantic name string
				uint32* stringLength = nullptr;
				DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&stringLength, sizeof(uint32));
				DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&PSODesc->InputLayout.pInputElementDescs[j].SemanticName, *stringLength, true);
			}
		}
		if (PSODesc->VS.BytecodeLength)
		{
			DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&PSODesc->VS.pShaderBytecode, PSODesc->VS.BytecodeLength, bBackShadersWithSystemMemory);
		}
		if (PSODesc->MS.BytecodeLength)
		{
			DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&PSODesc->MS.pShaderBytecode, PSODesc->MS.BytecodeLength, bBackShadersWithSystemMemory);
		}
		if (PSODesc->AS.BytecodeLength)
		{
			DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&PSODesc->AS.pShaderBytecode, PSODesc->AS.BytecodeLength, bBackShadersWithSystemMemory);
		}
		if (PSODesc->PS.BytecodeLength)
		{
			DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&PSODesc->PS.pShaderBytecode, PSODesc->PS.BytecodeLength, bBackShadersWithSystemMemory);
		}
		if (PSODesc->GS.BytecodeLength)
		{
			DiskCaches[PSO_CACHE_GRAPHICS].SetPointerAndAdvanceFilePosition((void**)&PSODesc->GS.pShaderBytecode, PSODesc->GS.BytecodeLength, bBackShadersWithSystemMemory);
		}

		ReadBackShaderBlob(*PSODesc, PSO_CACHE_GRAPHICS);

		if (!DiskCaches[PSO_CACHE_GRAPHICS].IsInErrorState())
		{
			// Only reload PSOs that match the LDA mask, or else it will fail.
			if (FRHIGPUMask::All().GetNative() == Desc->Desc.NodeMask)
			{
				// Add PSO to low level cache.
				FD3D12PipelineState* PipelineState = nullptr;
				AddToLowLevelCache(*Desc, &PipelineState, [this](FD3D12PipelineState** PipelineState, const FD3D12LowLevelGraphicsPipelineStateDesc& Desc)
				{
					// Actually create the PSO.
					const GraphicsPipelineCreationArgs Args(&Desc, PipelineLibrary.GetReference());
				#if D3D12RHI_USE_ASYNC_PRELOAD
					(*PipelineState)->CreateAsync(Args);
				#else
					(*PipelineState)->Create(Args);
				#endif
				});
			}
		}
		else
		{
			UE_LOGF(LogD3D12RHI, Warning, "PSO Cache read error!");
			break;
		}
	}

	const uint32 NumComputePSOs = DiskCaches[PSO_CACHE_COMPUTE].GetNumPSOs();
	UE_LOGF(LogD3D12RHI, Log, "Reading %u Compute PSO(s) from the disk cache.", NumComputePSOs);
	for (uint32 i = 0; i < NumComputePSOs; i++)
	{
		FD3D12ComputePipelineStateDesc* Desc = nullptr;
		DiskCaches[PSO_CACHE_COMPUTE].SetPointerAndAdvanceFilePosition((void**)&Desc, sizeof(*Desc));
		FD3D12_COMPUTE_PIPELINE_STATE_DESC* PSODesc = &Desc->Desc;

		Desc->pRootSignature = nullptr;
		// Saved with the desc, but it pointed at a session of the run that wrote the cache.
		Desc->SetPSDBSession(GetDefaultExplicitPSDBSession(*GetParentAdapter(), Desc->UsesES31Shaders()));
		SIZE_T* RSBlobLength = nullptr;
		DiskCaches[PSO_CACHE_COMPUTE].SetPointerAndAdvanceFilePosition((void**)&RSBlobLength, sizeof(*RSBlobLength));
		if (RSBlobLength && *RSBlobLength > 0)
		{
			FD3D12QuantizedBoundShaderState* QBSS = nullptr;
			DiskCaches[PSO_CACHE_COMPUTE].SetPointerAndAdvanceFilePosition((void**)&QBSS, sizeof(*QBSS));

			FD3D12RootSignatureManager* const RootSignatureManager = GetParentAdapter()->GetRootSignatureManager();
			FD3D12RootSignature* const RootSignature = RootSignatureManager->GetRootSignature(*QBSS);
			PSODesc->pRootSignature = RootSignature->GetRootSignature();
			check(PSODesc->pRootSignature);
		}
		if (PSODesc->CS.BytecodeLength)
		{
			DiskCaches[PSO_CACHE_COMPUTE].SetPointerAndAdvanceFilePosition((void**)&PSODesc->CS.pShaderBytecode, PSODesc->CS.BytecodeLength, bBackShadersWithSystemMemory);
		}

		ReadBackShaderBlob(*PSODesc, PSO_CACHE_COMPUTE);

		if (!DiskCaches[PSO_CACHE_COMPUTE].IsInErrorState())
		{
			// Only reload PSOs that match the LDA mask, or else it will fail.
			if (FRHIGPUMask::All().GetNative() == Desc->Desc.NodeMask)
			{
				Desc->CombinedHash = FD3D12PipelineStateCache::HashPSODesc(*Desc);

				// Add PSO to low level cache.
				FD3D12PipelineState* PipelineState = nullptr;
				AddToLowLevelCache(*Desc, &PipelineState, [&](FD3D12PipelineState* PipelineState, const FD3D12ComputePipelineStateDesc& Desc)
				{
					// Actually create the PSO.
					const ComputePipelineCreationArgs Args(&Desc, PipelineLibrary.GetReference());
				#if D3D12RHI_USE_ASYNC_PRELOAD
					PipelineState->CreateAsync(Args);
				#else
					PipelineState->Create(Args);
				#endif
				});
			}
		}
		else
		{
			UE_LOGF(LogD3D12RHI, Warning, "PSO Cache read error!");
			break;
		}
	}
}

void FD3D12PipelineStateCache::AddToDiskCache(const FD3D12LowLevelGraphicsPipelineStateDesc& Desc, FD3D12PipelineState* PipelineState)
{
	FDiskCacheInterface& DiskCache = DiskCaches[PSO_CACHE_GRAPHICS];
	const FD3D12_GRAPHICS_PIPELINE_STATE_DESC &PsoDesc = Desc.Desc;

	//TODO: Optimize by only storing unique pointers
	if (!DiskCache.IsInErrorState())
	{
		// The disk cache stores classic ID3D12PipelineState data. Generic program (partial program)
		// PSOs use ID3D12StateObject and cannot be meaningfully cached here -- skip them.
		// On reload, PreRasterPartial/PSPartial will be null (resolved again by ResolvePartialProgramCollections
		// when the PSO is created).
#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
		if (PipelineState->HasStateObject())
		{
			return;
		}
#endif

		FD3D12LowLevelGraphicsPipelineStateDesc DescToCache = Desc;
#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
		DescToCache.PreRasterPartial = nullptr;
		DescToCache.PSPartial        = nullptr;
		DescToCache.PartialProgramFallback = EPartialProgramFallback::Num;
#endif
		DiskCache.AppendData(&DescToCache, sizeof(DescToCache));

		ID3DBlob* const pRSBlob = Desc.pRootSignature ? Desc.pRootSignature->GetRootSignatureBlob() : nullptr;
		const SIZE_T RSBlobLength = pRSBlob ? pRSBlob->GetBufferSize() : 0;
		DiskCache.AppendData((void*)(&RSBlobLength), sizeof(RSBlobLength));
		if (RSBlobLength > 0)
		{
			// Save the quantized bound shader state so we can use the root signature manager to deduplicate and handle root signature creation.
			check(Desc.pRootSignature->GetRootSignature() == PsoDesc.pRootSignature);
			FD3D12RootSignatureManager* const RootSignatureManager = GetParentAdapter()->GetRootSignatureManager();
			const FD3D12QuantizedBoundShaderState QBSS = RootSignatureManager->GetQuantizedBoundShaderState(Desc.pRootSignature);
			DiskCache.AppendData(&QBSS, sizeof(QBSS));
		}
		if (PsoDesc.InputLayout.NumElements)
		{
			//Save the layout structs
			DiskCache.AppendData((void*)PsoDesc.InputLayout.pInputElementDescs, PsoDesc.InputLayout.NumElements * sizeof(D3D12_INPUT_ELEMENT_DESC));
			for (uint32 i = 0; i < PsoDesc.InputLayout.NumElements; i++)
			{
				//Save the Semantic name string
				uint32 stringLength = (uint32)FPlatformString::Strnlen(PsoDesc.InputLayout.pInputElementDescs[i].SemanticName, IL_MAX_SEMANTIC_NAME);
				stringLength++; // include the NULL char
				DiskCache.AppendData((void*)&stringLength, sizeof(stringLength));
				DiskCache.AppendData((void*)PsoDesc.InputLayout.pInputElementDescs[i].SemanticName, stringLength);
			}
		}
		if (PsoDesc.VS.BytecodeLength)
		{
			DiskCache.AppendData((void*)PsoDesc.VS.pShaderBytecode, PsoDesc.VS.BytecodeLength);
		}
		if (PsoDesc.MS.BytecodeLength)
		{
			DiskCache.AppendData((void*)PsoDesc.MS.pShaderBytecode, PsoDesc.MS.BytecodeLength);
		}
		if (PsoDesc.AS.BytecodeLength)
		{
			DiskCache.AppendData((void*)PsoDesc.AS.pShaderBytecode, PsoDesc.AS.BytecodeLength);
		}
		if (PsoDesc.PS.BytecodeLength)
		{
			DiskCache.AppendData((void*)PsoDesc.PS.pShaderBytecode, PsoDesc.PS.BytecodeLength);
		}
		if (PsoDesc.GS.BytecodeLength)
		{
			DiskCache.AppendData((void*)PsoDesc.GS.pShaderBytecode, PsoDesc.GS.BytecodeLength);
		}

		WriteOutShaderBlob(PSO_CACHE_GRAPHICS, PipelineState->GetPipelineState());

		DiskCache.Flush(DiskCache.GetNumPSOs() + 1);
	}
}

void FD3D12PipelineStateCache::AddToDiskCache(const FD3D12ComputePipelineStateDesc& Desc, FD3D12PipelineState* PipelineState)
{
	FDiskCacheInterface& DiskCache = DiskCaches[PSO_CACHE_COMPUTE];
	const FD3D12_COMPUTE_PIPELINE_STATE_DESC &PsoDesc = Desc.Desc;

	if (!DiskCache.IsInErrorState())
	{
		FD3D12ComputePipelineStateDesc DescToCache = Desc;
		DescToCache.SetPSDBSession(nullptr);
		DiskCache.AppendData(&DescToCache, sizeof(DescToCache));

		ID3DBlob* const pRSBlob = Desc.pRootSignature ? Desc.pRootSignature->GetRootSignatureBlob() : nullptr;
		const SIZE_T RSBlobLength = pRSBlob ? pRSBlob->GetBufferSize() : 0;
		DiskCache.AppendData((void*)(&RSBlobLength), sizeof(RSBlobLength));
		if (RSBlobLength > 0)
		{
			// Save the quantized bound shader state so we can use the root signature manager to deduplicate and handle root signature creation.
			CA_SUPPRESS(6011);
			check(Desc.pRootSignature->GetRootSignature() == PsoDesc.pRootSignature);
			FD3D12RootSignatureManager* const RootSignatureManager = GetParentAdapter()->GetRootSignatureManager();
			const FD3D12QuantizedBoundShaderState QBSS = RootSignatureManager->GetQuantizedBoundShaderState(Desc.pRootSignature);
			DiskCache.AppendData(&QBSS, sizeof(QBSS));	
		}
		if (PsoDesc.CS.BytecodeLength)
		{
			DiskCache.AppendData((void*)PsoDesc.CS.pShaderBytecode, PsoDesc.CS.BytecodeLength);
		}

		WriteOutShaderBlob(PSO_CACHE_COMPUTE, PipelineState->GetPipelineState());

		DiskCache.Flush(DiskCache.GetNumPSOs() + 1);
	}
}

void FD3D12PipelineStateCache::WriteOutShaderBlob(PSO_CACHE_TYPE Cache, ID3D12PipelineState* APIPso)
{
	if (!DiskCaches[Cache].IsInErrorState() && !DiskBinaryCache.IsInErrorState())
	{
		if (UseCachedBlobs())
		{
			TRefCountPtr<ID3DBlob> cachedBlob;
			HRESULT result = APIPso->GetCachedBlob(cachedBlob.GetInitReference());
			VERIFYD3D12RESULT(result);
			if (SUCCEEDED(result))
			{
				SIZE_T bufferSize = cachedBlob->GetBufferSize();

				SIZE_T currentOffset = DiskBinaryCache.GetCurrentOffset();
				DiskBinaryCache.AppendData(cachedBlob->GetBufferPointer(), bufferSize);

				DiskCaches[Cache].AppendData(&currentOffset, sizeof(currentOffset));
				DiskCaches[Cache].AppendData(&bufferSize, sizeof(bufferSize));

				DiskBinaryCache.Flush(DiskBinaryCache.GetNumPSOs() + 1);
			}
			else
			{
				check(false);
				SIZE_T bufferSize = 0;
				DiskCaches[Cache].AppendData(&bufferSize, sizeof(bufferSize));
				DiskCaches[Cache].AppendData(&bufferSize, sizeof(bufferSize));
			}
		}
		else
		{
			SIZE_T bufferSize = 0;
			DiskCaches[Cache].AppendData(&bufferSize, sizeof(bufferSize));
			DiskCaches[Cache].AppendData(&bufferSize, sizeof(bufferSize));
		}
	}
}

void FD3D12PipelineStateCache::Close()
{
	FRWScopeLock Lock(DiskCachesCS, SLT_Write);

	// Write driver-optimized PSOs to the disk cache.
	TArray<BYTE> LibraryData;
	const bool bOverwriteExistingPipelineLibrary = true;
	if (UsePipelineLibrary() && bOverwriteExistingPipelineLibrary)
	{
		// Serialize the Library.
		const SIZE_T LibrarySize = PipelineLibrary->GetSerializedSize();
		if (LibrarySize)
		{
			LibraryData.AddUninitialized(LibrarySize);
			check(LibraryData.Num() == LibrarySize);

			UE_LOGF(LogD3D12RHI, Log, "Serializing Pipeline Library to disk (%llu KiB).", LibrarySize / 1024ll);
			VERIFYD3D12RESULT(PipelineLibrary->Serialize(LibraryData.GetData(), LibrarySize));

			// Write the Library to disk (overwrite existing data).
			DiskBinaryCache.Reset(FDiskCacheInterface::RESET_TO_FIRST_OBJECT);
			const bool bSuccess = DiskBinaryCache.AppendData(LibraryData.GetData(), LibrarySize);
			UE_CLOGF(!bSuccess, LogD3D12RHI, Warning, "Failed to write Pipeline Library to disk.");
		}
	}

	DiskBinaryCache.Close(0);

	CleanupPipelineStateCaches();

	PipelineLibrary.SafeRelease();
}

void FD3D12PipelineStateCache::Init(FString& GraphicsCacheFileName, FString& ComputeCacheFileName, FString& DriverBlobFileName)
{
	FRWScopeLock Lock(DiskCachesCS, SLT_Write);

	const bool bEnableGeneralPipelineStateDiskCaches = CVarPipelineStateDiskCache.GetValueOnAnyThread() != 0;
	UE_CLOGF(!bEnableGeneralPipelineStateDiskCaches, LogD3D12RHI, Display, "Not using pipeline state disk cache per r.D3D12.PSO.DiskCache=0");
	
	const bool bEnableDriverOptimizedPipelineStateDiskCaches = CVarDriverOptimizedPipelineStateDiskCache.GetValueOnAnyThread() != 0;
	UE_CLOGF(!bEnableDriverOptimizedPipelineStateDiskCaches, LogD3D12RHI, Display, "Not using driver-optimized pipeline state disk cache per r.D3D12.PSO.DriverOptimizedDiskCache=0");
	bUseAPILibaries = bEnableDriverOptimizedPipelineStateDiskCaches;

	DiskCaches[PSO_CACHE_GRAPHICS].Init(GraphicsCacheFileName, bEnableGeneralPipelineStateDiskCaches);
	DiskCaches[PSO_CACHE_COMPUTE].Init(ComputeCacheFileName, bEnableGeneralPipelineStateDiskCaches);
	DiskBinaryCache.Init(DriverBlobFileName, bEnableDriverOptimizedPipelineStateDiskCaches);

	DiskCaches[PSO_CACHE_GRAPHICS].Reset(FDiskCacheInterface::RESET_TO_FIRST_OBJECT);
	DiskCaches[PSO_CACHE_COMPUTE].Reset(FDiskCacheInterface::RESET_TO_FIRST_OBJECT);
	DiskBinaryCache.Reset(FDiskCacheInterface::RESET_TO_AFTER_LAST_OBJECT);
	
	if (bUseAPILibaries)
	{
		// Create a pipeline library if the system supports it.
		ID3D12Device1* pDevice1 = GetParentAdapter()->GetD3DDevice1();
		if (pDevice1)
		{
			const SIZE_T LibrarySize = DiskBinaryCache.GetSizeInBytes();
			void* pLibraryBlob = LibrarySize ? DiskBinaryCache.GetDataAtStart() : nullptr;

			if (pLibraryBlob)
			{
				UE_LOGF(LogD3D12RHI, Log, "Creating Pipeline Library from existing disk cache (%llu KiB).", LibrarySize / 1024ll);
			}
			else
			{
				UE_LOGF(LogD3D12RHI, Log, "Creating new Pipeline Library.");
			}

			const HRESULT HResult = pDevice1->CreatePipelineLibrary(pLibraryBlob, LibrarySize, IID_PPV_ARGS(PipelineLibrary.GetInitReference()));

			// E_INVALIDARG if the blob is corrupted or unrecognized. D3D12_ERROR_DRIVER_VERSION_MISMATCH if the provided data came from 
			// an old driver or runtime. D3D12_ERROR_ADAPTER_NOT_FOUND if the data came from different hardware.
			if (DXGI_ERROR_UNSUPPORTED == HResult)
			{
				UE_LOGF(LogD3D12RHI, Log, "The driver doesn't support Pipeline Libraries.");
			}
			else if (FAILED(HResult))
			{
				UE_LOGF(LogD3D12RHI, Log, "Create Pipeline Library failed. Perhaps the Library has stale PSOs for the current HW or driver. Clearing the disk cache and trying again...");

				// TODO: In the case of D3D12_ERROR_ADAPTER_NOT_FOUND, we don't really need to clear the cache, we just need to try another one. We should really have a cache per adapter.
				DiskBinaryCache.ClearAndReinitialize();
				check(DiskBinaryCache.GetSizeInBytes() == 0);

				VERIFYD3D12RESULT(pDevice1->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(PipelineLibrary.GetInitReference())));
			}

			SetD3D12ObjectName(PipelineLibrary, L"Pipeline Library");
		}
	}
}

bool FD3D12PipelineStateCache::IsInErrorState() const
{
	return (DiskCaches[PSO_CACHE_GRAPHICS].IsInErrorState() ||
		DiskCaches[PSO_CACHE_COMPUTE].IsInErrorState() ||
		(bUseAPILibaries && DiskBinaryCache.IsInErrorState()));
}

FD3D12PipelineStateCache::FD3D12PipelineStateCache(FD3D12Adapter* InParent)
	: FD3D12PipelineStateCacheBase(InParent)
	, bUseAPILibaries(true)
{
}

FD3D12PipelineStateCache::~FD3D12PipelineStateCache()
{
}

#if LOG_PSO_CREATES
	/** Accumulative time spent creating pipeline states. */
	FTotalTimeAndCount GD3D12CreatePSOTime;
#endif

DECLARE_CYCLE_STAT(TEXT("Create time"), STAT_PSOCreateTime, STATGROUP_D3D12PipelineState);

static void DumpShaderAsm(FString& String, const D3D12_SHADER_BYTECODE& Shader)
{
#if D3D12RHI_USE_D3DDISASSEMBLE
	if (Shader.pShaderBytecode)
	{
		// This function needs to load the bundled version of d3dcompiler lib explicitly. Implicit linking results
		// in picking up the system lib by both the engine and SCWs (which links to this module), which makes
		// the shader compilation system-dependent.
		static pD3DDisassemble D3DDisasmFunc = nullptr;
		if (D3DDisasmFunc == nullptr)
		{
			static HMODULE CompilerDLL = NULL;	// not nullptr as the return value of LoadLibrary remains defined as NULL
#if PLATFORM_CPU_ARM_FAMILY && !PLATFORM_WINDOWS_ARM64EC
			static const TCHAR* CompilerPath = TEXT("Binaries/ThirdParty/Windows/DirectX/arm64/d3dcompiler_47.dll");
#else
			static const TCHAR* CompilerPath = TEXT("Binaries/ThirdParty/Windows/DirectX/x64/d3dcompiler_47.dll");
#endif
			if (CompilerDLL == NULL)
			{
				CompilerDLL = LoadLibrary(*(FPaths::EngineDir() / CompilerPath));
			}

			if (CompilerDLL != NULL)
			{
				D3DDisasmFunc = (pD3DDisassemble)(void*)(GetProcAddress(CompilerDLL, "D3DDisassemble"));
			}
		}

		if (D3DDisasmFunc)
		{
			ID3DBlob* blob = nullptr;
			if (SUCCEEDED(D3DDisasmFunc(Shader.pShaderBytecode, Shader.BytecodeLength, 0, "", &blob)))
			{
				String.Appendf(TEXT("%.*hs\n"), uint32(blob->GetBufferSize()), static_cast<const char*>(blob->GetBufferPointer()));
				blob->Release();
			}
		}
	}
#endif
}

static void DumpGraphicsPSO(const FD3D12_GRAPHICS_PIPELINE_STATE_DESC& Desc, const TCHAR* Name)
{
	FString String;

	// Reduce log spam under catastrophic failure scenarios. Only dump the first bunch of PSOs for debugging. For the rest, only output the hash.
	static int32 Counter = 0;
	++Counter;
	if (Counter < 10)
	{
		String.Appendf(TEXT("AlphaToCoverageEnable = %u\n"),  Desc.BlendState.AlphaToCoverageEnable);
		String.Appendf(TEXT("IndependentBlendEnable = %u\n"), Desc.BlendState.IndependentBlendEnable);

		uint32 NumBlendRT = Desc.BlendState.IndependentBlendEnable? Desc.RTFormatArray.NumRenderTargets : 1;
		for (uint32 Index = 0; Index < NumBlendRT; ++Index)
		{
			const D3D12_RENDER_TARGET_BLEND_DESC& BlendDesc = Desc.BlendState.RenderTarget[Index];

			String.Appendf(TEXT("RenderTarget[%u] = { %u, %u, 0x%X, 0x%X, 0x%X, 0x%X, 0x%X, 0x%X, 0x%X, 0x%X }\n"),
				Index,
				BlendDesc.BlendEnable,
				BlendDesc.LogicOpEnable,
				BlendDesc.SrcBlend,
				BlendDesc.DestBlend,
				BlendDesc.BlendOp,
				BlendDesc.SrcBlendAlpha,
				BlendDesc.DestBlendAlpha,
				BlendDesc.BlendOpAlpha,
				BlendDesc.LogicOp,
				BlendDesc.RenderTargetWriteMask);
		}

		String.Appendf(TEXT("SampleMask = 0x%X\n"),          Desc.SampleMask);

		const D3D12_RASTERIZER_DESC& RSState = Desc.RasterizerState;
		String.Appendf(TEXT("FillMode = %u\n"),              RSState.FillMode);
		String.Appendf(TEXT("CullMode = %u\n"),              RSState.CullMode);
		String.Appendf(TEXT("FrontCounterClockwise = %u\n"), RSState.FrontCounterClockwise);
		String.Appendf(TEXT("DepthBias = %d\n"),             RSState.DepthBias);
		String.Appendf(TEXT("DepthBiasClamp = %f\n"),        RSState.DepthBiasClamp);
		String.Appendf(TEXT("SlopeScaledDepthBias = %f\n"),  RSState.SlopeScaledDepthBias);
		String.Appendf(TEXT("DepthClipEnable = %u\n"),       RSState.DepthClipEnable);
		String.Appendf(TEXT("MultisampleEnable = %u\n"),     RSState.MultisampleEnable);
		String.Appendf(TEXT("AntialiasedLineEnable = %u\n"), RSState.AntialiasedLineEnable);
		String.Appendf(TEXT("ForcedSampleCount = %u\n"),     RSState.ForcedSampleCount);
		String.Appendf(TEXT("ConservativeRaster = %u\n"),    RSState.ConservativeRaster);

		const D3D12_DEPTH_STENCIL_DESC1& DSState = Desc.DepthStencilState;
		String.Appendf(TEXT("DepthEnable = %u\n"),               DSState.DepthEnable);
		String.Appendf(TEXT("DepthWriteMask = %u\n"),            DSState.DepthWriteMask);
		String.Appendf(TEXT("DepthFunc = %u\n"),                 DSState.DepthFunc);
		String.Appendf(TEXT("StencilEnable = %u\n"),             DSState.StencilEnable);
		String.Appendf(TEXT("StencilReadMask = 0x%X\n"),         DSState.StencilReadMask);
		String.Appendf(TEXT("StencilWriteMask = 0x%X\n"),        DSState.StencilWriteMask);
		String.Appendf(TEXT("FrontFace = { %u, %u, %u, %u }\n"), DSState.FrontFace.StencilFailOp, DSState.FrontFace.StencilDepthFailOp, DSState.FrontFace.StencilFailOp, DSState.FrontFace.StencilFunc);
		String.Appendf(TEXT("BackFace  = { %u, %u, %u, %u }\n"), DSState.BackFace.StencilFailOp,  DSState.BackFace.StencilDepthFailOp,  DSState.BackFace.StencilFailOp,  DSState.BackFace.StencilFunc);

		String.Appendf(TEXT("InputLayout.NumElements = %u\n"), Desc.InputLayout.NumElements);
		for (uint32 Index = 0; Index < Desc.InputLayout.NumElements; ++Index)
		{
			const D3D12_INPUT_ELEMENT_DESC& ILDesc = Desc.InputLayout.pInputElementDescs[Index];

			String.Appendf(TEXT("InputLayout[%u] = { \"%S\", %u, 0x%X, %u, %u, 0x%X, %u }\n"),
				Index, ILDesc.SemanticName, ILDesc.SemanticIndex, ILDesc.Format, ILDesc.InputSlot, ILDesc.AlignedByteOffset, ILDesc.InputSlotClass, ILDesc.InstanceDataStepRate);
		}

		String.Appendf(TEXT("IBStripCutValue = 0x%X\n"), Desc.IBStripCutValue);
		String.Appendf(TEXT("PrimitiveTopologyType = 0x%X\n"), Desc.PrimitiveTopologyType);
		String.Appendf(TEXT("NumRenderTargets = %u\n"), Desc.RTFormatArray.NumRenderTargets);
		for (uint32 Index = 0; Index < Desc.RTFormatArray.NumRenderTargets; ++Index)
		{
			String.Appendf(TEXT("RTVFormats[%u] = 0x%X\n"), Index, Desc.RTFormatArray.RTFormats[Index]);
		}
		String.Appendf(TEXT("DSVFormat = 0x%X\n"), Desc.DSVFormat);
		String.Appendf(TEXT("SampleDesc = { %u, %u }\n"), Desc.SampleDesc.Count, Desc.SampleDesc.Quality);
		String.Appendf(TEXT("NodeMask = 0x%X\n"), Desc.NodeMask);
		String.Appendf(TEXT("Flags = 0x%X\n"), Desc.Flags);

		DumpShaderAsm(String, Desc.VS);
		DumpShaderAsm(String, Desc.MS);
		DumpShaderAsm(String, Desc.AS);
		DumpShaderAsm(String, Desc.GS);
		DumpShaderAsm(String, Desc.PS);
	}

	UE_LOGF(LogD3D12RHI, Warning, "Failed to create graphics PSO with combined hash 0x%ls:\n%ls", Name, *String);
}

static void DumpComputePSO(const FD3D12_COMPUTE_PIPELINE_STATE_DESC& Desc, const TCHAR* Name)
{
	static int32 Counter = 0;

	FString String;

	// Reduce log spam under catastrophic failure scenarios. Only dump the first bunch of PSOs for debugging. For the rest, only output the hash.
	++Counter;
	if (Counter < 10)
	{
		DumpShaderAsm(String, Desc.CS);
	}

	UE_LOGF(LogD3D12RHI, Warning, "Failed to create compute PSO with combined hash 0x%ls:\n%ls", Name, *String);
}

// Thread-safe create graphics/compute pipeline state. Conditionally load/store the PSO using a Pipeline Library.
static HRESULT CreatePipelineStateFromStream(ID3D12PipelineState*& PSO, ID3D12Device2* Device, const D3D12_PIPELINE_STATE_STREAM_DESC* Desc, ID3D12PipelineLibrary1* Library, const TCHAR* Name)
{
	HRESULT hr;
	if (Library)
	{
		// Try to load the PSO from the library.
		hr = Library->LoadPipeline(Name, Desc, IID_PPV_ARGS(&PSO));
		if (hr == E_INVALIDARG)
		{
			// The name doesn't exist or the input desc doesn't match the data in the library, just create the PSO.
			{
				SCOPE_CYCLE_COUNTER(STAT_PSOCreateTime);
				hr = Device->CreatePipelineState(Desc, IID_PPV_ARGS(&PSO));
			}

			if (SUCCEEDED(hr))
			{
				// Try to save the PSO to the library for another time. The PSO is valid even if this fails.
				const HRESULT StoreResult = Library->StorePipeline(Name, PSO);
				check(StoreResult != E_INVALIDARG);
				if (FAILED(StoreResult))
				{
					UE_LOGF(LogD3D12RHI, Warning, "Failed to store pipeline state with combined hash %ls in the pipeline library, error %x.", Name, StoreResult);
				}
			}
		}
	}
	else
	{
		SCOPE_CYCLE_COUNTER(STAT_PSOCreateTime);
		hr = Device->CreatePipelineState(Desc, IID_PPV_ARGS(&PSO));
		if (FAILED(hr))
		{
			UE_LOGF(LogD3D12RHI, Error, "Failed to create pipeline state with combined hash %ls, error %x.", Name, hr);
		}
	}

	return hr;
}

#if D3D12RHI_USE_EXPLICIT_PSDBS
// Every stream subobject is pointer aligned, so the PSDB subobject can directly follow the base stream.
template<typename TStream>
struct TExplicitPSDBPipelineStateStream
{
	TStream Stream;
	CD3DX12_PIPELINE_STATE_STREAM_PSDB PSDB;
};
#endif // D3D12RHI_USE_EXPLICIT_PSDBS

// Creates the PSO from Stream, adding PSDBSession when it is not null.
template<typename TStream>
static HRESULT CreatePipelineStateFromTypedStream(ID3D12PipelineState*& PSO, FD3D12Adapter* Adapter, TStream& Stream, ID3D12PipelineLibrary1* Library, const TCHAR* Name, ID3D12ShaderCacheSession1* PSDBSession)
{
	ID3D12Device2* const Device2 = Adapter->GetD3DDevice2();

#if D3D12RHI_USE_EXPLICIT_PSDBS
	if (PSDBSession != nullptr)
	{
		TExplicitPSDBPipelineStateStream<TStream> PSDBStream;
		PSDBStream.Stream = Stream;
		PSDBStream.PSDB = D3D12_SHADER_CACHE_SESSION_SUBOBJECT_DESC{ PSDBSession, D3D12_SHADER_CACHE_SESSION_SUBOBJECT_FLAG_NONE };
		const D3D12_PIPELINE_STATE_STREAM_DESC PSDBStreamDesc = { sizeof(PSDBStream), &PSDBStream };
		return CreatePipelineStateFromStream(PSO, Device2, &PSDBStreamDesc, Library, Name);
	}
#endif // D3D12RHI_USE_EXPLICIT_PSDBS

	const D3D12_PIPELINE_STATE_STREAM_DESC StreamDesc = { sizeof(Stream), &Stream };
	return CreatePipelineStateFromStream(PSO, Device2, &StreamDesc, Library, Name);
}

static bool IsFatalPipelineCreationResult(HRESULT hr)
{
	return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG || hr == E_OUTOFMEMORY;
}

static inline void FastHashName(wchar_t Name[17], uint64 Hash)
{
	for (int32 i = 0; i < 16; i++)
	{
		Hash = (Hash << 4) | (Hash >> 60); // rol
		auto Ch = (Hash & 0xF);
		Name[i] = Ch + ((Ch < 10)? '0' : 'A' - 10);
	}
	Name[16] = 0;
}

static void CreatePipelineStateWrapper(ID3D12PipelineState** PSO, FD3D12Adapter* Adapter, const GraphicsPipelineCreationArgs_POD* CreationArgs)
{
	// Get the pipeline state name, currently based on the hash.
	wchar_t Name[17];
	FastHashName(Name, CreationArgs->Desc.CombinedHash);

#if LOG_PSO_CREATES
	const FString CreatePipelineStateMessage = FString::Printf(TEXT("CreateGraphicsPipelineState (Hash = %s)"), Name);
	SCOPE_LOG_TIME(*CreatePipelineStateMessage, &GD3D12CreatePSOTime);
#endif

	// Use pipeline streams if the system supports it.
	ID3D12Device2* const pDevice2 = Adapter->GetD3DDevice2();
	check(pDevice2);

	ID3D12ShaderCacheSession1* const PSDBSession = GetDefaultExplicitPSDBSession(*Adapter, CreationArgs->Desc.UsesES31Shaders());
#if PLATFORM_SUPPORTS_MESH_SHADERS
	if (CreationArgs->Desc.UsesMeshShaders())
	{
		FD3D12_MESH_PIPELINE_STATE_STREAM Stream = CreationArgs->Desc.Desc.MeshPipelineStateStream();
		HRESULT hr = CreatePipelineStateFromTypedStream(*PSO, Adapter, Stream, static_cast<ID3D12PipelineLibrary1*>(CreationArgs->Library), Name, PSDBSession);	// Static cast to ID3D12PipelineLibrary1 since we already checked for ID3D12Device2.
		if (FAILED(hr))
		{
			// Always dump the graphics PSO state - internal driver compiler error can still return DXGI_ERROR_DEVICE_REMOVED
			DumpGraphicsPSO(CreationArgs->Desc.Desc, Name);

			// Catch GPU crashes and out of memory errors explicitly.
			if (IsFatalPipelineCreationResult(hr))
			{
				VERIFYD3D12RESULT_EX(hr, pDevice2);
			}
		}
	}
	else
#endif // PLATFORM_SUPPORTS_MESH_SHADERS
	{
		FD3D12_GRAPHICS_PIPELINE_STATE_STREAM Stream = CreationArgs->Desc.Desc.PipelineStateStream();
		HRESULT hr = CreatePipelineStateFromTypedStream(*PSO, Adapter, Stream, static_cast<ID3D12PipelineLibrary1*>(CreationArgs->Library), Name, PSDBSession);	// Static cast to ID3D12PipelineLibrary1 since we already checked for ID3D12Device2.
		if (FAILED(hr))
		{
			// Always dump the graphics PSO state - internal driver compiler error can still return DXGI_ERROR_DEVICE_REMOVED
			DumpGraphicsPSO(CreationArgs->Desc.Desc, Name);

			// Catch GPU crashes and out of memory errors explicitly.
			if (IsFatalPipelineCreationResult(hr))
			{
				VERIFYD3D12RESULT_EX(hr, pDevice2);
			}
		}
	}
}

static void CreatePipelineStateWrapper(ID3D12PipelineState** PSO, FD3D12Adapter* Adapter, const ComputePipelineCreationArgs_POD* CreationArgs)
{
	// Get the pipeline state name, currently based on the hash.
	wchar_t Name[17];
	FastHashName(Name, CreationArgs->Desc.CombinedHash);

#if LOG_PSO_CREATES
	const FString CreatePipelineStateMessage = FString::Printf(TEXT("CreateComputePipelineState (Hash = %s)"), Name);
	SCOPE_LOG_TIME(*CreatePipelineStateMessage, &GD3D12CreatePSOTime);
#endif

	ID3D12Device2* const pDevice2 = Adapter->GetD3DDevice2();
	check(pDevice2);

	FD3D12_COMPUTE_PIPELINE_STATE_STREAM Stream = CreationArgs->Desc.Desc.PipelineStateStream();

	// Static cast to ID3D12PipelineLibrary1 since we already checked for ID3D12Device2.
	// The shader's library PSDB (or the default one), resolved when the desc was built
	HRESULT hr = CreatePipelineStateFromTypedStream(*PSO, Adapter, Stream, static_cast<ID3D12PipelineLibrary1*>(CreationArgs->Library), Name, CreationArgs->Desc.GetPSDBSession());
	if (FAILED(hr))
	{
		// First check if D3D device removed, hung or out of memory and handle that separately 
		if (IsFatalPipelineCreationResult(hr))
		{
			VERIFYD3D12RESULT_EX(hr, pDevice2);
		}
		else
		{
			DumpComputePSO(CreationArgs->Desc.Desc, Name);
		}
	}
}

#if D3D12RHI_NEEDS_VENDOR_EXTENSIONS

#if WITH_NVAPI
static FORCEINLINE NVAPI_D3D12_PSO_SET_SHADER_EXTENSION_SLOT_DESC GetNVShaderExtensionDesc(uint32 UavSlot)
{
	// https://developer.nvidia.com/unlocking-gpu-intrinsics-hlsl
	NVAPI_D3D12_PSO_SET_SHADER_EXTENSION_SLOT_DESC ShdExtensionDesc;
	ShdExtensionDesc.psoExtension = NV_PSO_SET_SHADER_EXTNENSION_SLOT_AND_SPACE;
	ShdExtensionDesc.baseVersion = NV_PSO_EXTENSION_DESC_VER;
	ShdExtensionDesc.version = NV_SET_SHADER_EXTENSION_SLOT_DESC_VER;
	ShdExtensionDesc.uavSlot = UavSlot;
#if 0 // TEMP_RENDERDOC_WORKAROUND
	// TODO: Temp workaround until RenderDoc fixes SM 5.0 opcode detection (need to ignore register space)
	ShdExtensionDesc.registerSpace = 0xFFFFFFFF;
#else
	ShdExtensionDesc.registerSpace = UE_HLSL_SPACE_NV_SHADER_EXTN;
#endif
	return ShdExtensionDesc;
}
#endif

template<typename TCreationArgs>
static void CreatePipelineStateWithExtensions(ID3D12PipelineState** PSO, FD3D12Adapter* Adapter, const TCreationArgs* CreationArgs, TArrayView<const FShaderCodeVendorExtension> VendorExtensions)
{
	for (const FShaderCodeVendorExtension& Extension : VendorExtensions)
	{
		// Optional vendor extensions may be present in the shader on GPUs from a different vendor, in which case we skip vendor specific setup.
		if (Extension.bIsOptional && Extension.VendorId != GetRHIDeviceVendorId())
		{
			continue;
		}

#if WITH_NVAPI
		if (Extension.VendorId == EGpuVendorId::Nvidia)
		{
			if (Extension.Parameter.Type == EShaderParameterType::UAV)
			{
				const NVAPI_D3D12_PSO_SET_SHADER_EXTENSION_SLOT_DESC ShdExtensionDesc = GetNVShaderExtensionDesc(Extension.Parameter.BaseIndex);

				NvAPI_Status NvStatus = NvAPI_D3D12_SetNvShaderExtnSlotSpaceLocalThread(
					Adapter->GetD3DDevice(),
					ShdExtensionDesc.uavSlot,
					ShdExtensionDesc.registerSpace
				);

				CreatePipelineStateWrapper(PSO, Adapter, CreationArgs);

				if (NvStatus == NVAPI_OK)
				{
					// Reset to default configuration without vendor extensions.
					NvStatus = NvAPI_D3D12_SetNvShaderExtnSlotSpaceLocalThread(
						Adapter->GetD3DDevice(),
						0xFFFFFFFF,
						0
					);
					check(NvStatus == NVAPI_OK);
				}

				return;
			}
		}
#endif //  WITH_NVAPI
		if (Extension.VendorId == EGpuVendorId::Amd)
		{
			// https://github.com/GPUOpen-LibrariesAndSDKs/AGS_SDK/blob/master/ags_lib/hlsl/ags_shader_intrinsics_dx12.hlsl
			// No special create override needed, pass through to default:
			CreatePipelineStateWrapper(PSO, Adapter, CreationArgs);
			return;
		}
		else if (Extension.VendorId == EGpuVendorId::Intel)
		{
			// https://github.com/intel/intel-graphics-compiler/blob/master/inc/IntelExtensions.hlsl
			// No special create override needed, pass through to default:
			CreatePipelineStateWrapper(PSO, Adapter, CreationArgs);
			return;
		}
	}

	// All vendor extensions were optional and skipped (vendor mismatch). Create PSO normally.
	CreatePipelineStateWrapper(PSO, Adapter, CreationArgs);
}
#endif

#if !UE_BUILD_SHIPPING
static FString TempGetDXILDigestForETW(const D3D12_SHADER_BYTECODE& Bytecode)
{
	if (Bytecode.pShaderBytecode == nullptr || Bytecode.BytecodeLength < 20)
	{
		return TEXT("0");
	}
	return BytesToHex(static_cast<const uint8*>(Bytecode.pShaderBytecode) + 4, 16);
}
#endif

static void CreateGraphicsPipelineState(ID3D12PipelineState** PSO, FD3D12Adapter* Adapter, const GraphicsPipelineCreationArgs_POD* CreationArgs)
{
#if D3D12RHI_NEEDS_VENDOR_EXTENSIONS 
	if (CreationArgs->Desc.HasVendorExtensions())
	{
		// Need to merge extensions across all stages for a single PSO
		TArray<FShaderCodeVendorExtension, TInlineAllocator<2 /* VS + PS */>> MergedExtensions;

	#define MERGE_EXT(Initial) \
		if (CreationArgs->Desc.Initial##SExtensions != nullptr) \
		{ \
			for (const FShaderCodeVendorExtension& Extension : *CreationArgs->Desc.Initial##SExtensions) \
			{ \
				MergedExtensions.AddUnique(Extension); \
			} \
		}

		MERGE_EXT(V);
		MERGE_EXT(M);
		MERGE_EXT(A);
		MERGE_EXT(P);
		MERGE_EXT(G);
	#undef MERGE_EXT

		CreatePipelineStateWithExtensions(PSO, Adapter, CreationArgs, MergedExtensions);
	}
	else
#endif // D3D12RHI_NEEDS_VENDOR_EXTENSIONS
	{
		CreatePipelineStateWrapper(PSO, Adapter, CreationArgs);
	}

#if !UE_BUILD_SHIPPING
	// Include shader digests in the PSO name for ETW profiling.
	if (*PSO != nullptr)
	{
		const FD3D12_GRAPHICS_PIPELINE_STATE_DESC& GfxDesc = CreationArgs->Desc.Desc;
		const D3D12_SHADER_BYTECODE& PreRaster = GfxDesc.MS.pShaderBytecode != nullptr ? GfxDesc.MS : GfxDesc.VS;
		const FString Name = FString::Printf(TEXT("ASD_GFX_%s_%s"), *TempGetDXILDigestForETW(PreRaster), *TempGetDXILDigestForETW(GfxDesc.PS));
		(*PSO)->SetName(*Name);
	}
#endif
}

#if D3D12_PSO_CREATION_STATS || D3D12_PARTIAL_PROGRAM_STATS
DEFINE_LOG_CATEGORY_STATIC(LogD3D12PipelineCreation, Log, All);
#endif

// PSO creation timings, logged at Verbose. Partial-program events go to the same category so the
// classic path can serve as a baseline.
static void RecordComputePipelineState(const FD3D12ComputePipelineStateDesc& Desc, bool bSucceeded, uint64 StartCycles, bool bAsync)
{
#if D3D12_PSO_CREATION_STATS
	UE_LOGF(LogD3D12PipelineCreation, Verbose, "ComputePSO CS=%016llX ok=%d %.3f ms tid=%u async=%d",
		Desc.CSHash.Hash[0], bSucceeded ? 1 : 0, FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - StartCycles),
		FPlatformTLS::GetCurrentThreadId(), bAsync ? 1 : 0);
#endif
}

static void RecordClassicGraphicsPipelineState(const FD3D12LowLevelGraphicsPipelineStateDesc& Desc, bool bSucceeded, uint64 StartCycles, bool bAsync)
{
#if D3D12_PSO_CREATION_STATS
	const ShaderBytecodeHash& PreRasterHash = Desc.UsesMeshShaders() ? Desc.MSHash : Desc.VSHash;
	UE_LOGF(LogD3D12PipelineCreation, Verbose, "GraphicsPSO %ls=%016llX PS=%016llX ok=%d %.3f ms tid=%u async=%d",
		Desc.UsesMeshShaders() ? TEXT("MS") : TEXT("VS"), PreRasterHash.Hash[0], Desc.PSHash.Hash[0], bSucceeded ? 1 : 0,
		FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - StartCycles), FPlatformTLS::GetCurrentThreadId(), bAsync ? 1 : 0);
#endif
}

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS

#if D3D12_PARTIAL_PROGRAM_STATS
// Counts every partial-program collection, generic-program executable and classic-path fallback so
// totals can be compared with ASD state-object hit/miss telemetry. Summaries are logged at Log.
static const TCHAR* GetPartialProgramFallbackName(EPartialProgramFallback Reason)
{
	switch (Reason)
	{
	case EPartialProgramFallback::AmplificationShader:			return TEXT("AmplificationShader");
	case EPartialProgramFallback::MeshShader:					return TEXT("MeshShader");
	case EPartialProgramFallback::NoPixelShader:				return TEXT("NoPixelShader");
	case EPartialProgramFallback::MissingCollection:			return TEXT("MissingCollection");
	case EPartialProgramFallback::UnsupportedInputs:			return TEXT("UnsupportedInputs");
	case EPartialProgramFallback::NonTriangleTopology:			return TEXT("NonTriangleTopology");
	case EPartialProgramFallback::GeometryShader:				return TEXT("GeometryShader");
	case EPartialProgramFallback::AlphaToCoverage:				return TEXT("AlphaToCoverage");
	case EPartialProgramFallback::DualSourceBlend:				return TEXT("DualSourceBlend");
	case EPartialProgramFallback::ForcedSampleCount:			return TEXT("ForcedSampleCount");
	case EPartialProgramFallback::AntialiasedLine:				return TEXT("AntialiasedLine");
	case EPartialProgramFallback::GenericProgramFailed:			return TEXT("GenericProgramFailed");
	case EPartialProgramFallback::AsyncCreation:				return TEXT("AsyncCreation");
	default:													return TEXT("Unknown");
	}
}

struct FPartialProgramStats
{
	std::atomic<uint32> PreRasterCollectionsCreated = 0;
	std::atomic<uint32> PreRasterExcludePSCollectionsCreated = 0;
	std::atomic<uint32> PixelCollectionsCreated = 0;
	std::atomic<uint32> CollectionsFailed = 0;
	std::atomic<uint64> CollectionCycles = 0;
	std::atomic<uint32> GenericProgramsCreated = 0;
	std::atomic<uint32> GenericProgramsWithoutPixelShader = 0;
	std::atomic<uint32> GenericProgramsFailed = 0;
	std::atomic<uint64> GenericProgramCycles = 0;
	std::atomic<uint32> Fallbacks[(uint32)EPartialProgramFallback::Num] = {};
	std::atomic<uint32> UnsupportedPixelShaderPartialsSkipped = 0;
	std::atomic<uint32> RootSignatureMismatches = 0;
	std::atomic<uint32> StateObjectsCreated = 0;
};

static FPartialProgramStats GPartialProgramStats;

// Summaries are logged every this many state objects so a run can be read without a clean shutdown.
static constexpr uint32 PartialProgramStatsSummaryInterval = 256;

static void LogPartialProgramStats()
{
	const FPartialProgramStats& Stats = GPartialProgramStats;
	const uint32 PreRasterCollections = Stats.PreRasterCollectionsCreated.load();
	const uint32 PreRasterExcludePSCollections = Stats.PreRasterExcludePSCollectionsCreated.load();
	const uint32 PixelCollections = Stats.PixelCollectionsCreated.load();
	const uint32 GenericPrograms = Stats.GenericProgramsCreated.load();

	UE_LOGF(LogD3D12PipelineCreation, Log,
		"Stats: state objects %u = collections %u (pre-raster %u, pre-raster ExcludePS %u, pixel %u, failed %u, %.1f ms) + generic programs %u (without PS %u, failed %u, %.1f ms)",
		Stats.StateObjectsCreated.load(),
		PreRasterCollections + PreRasterExcludePSCollections + PixelCollections + Stats.CollectionsFailed.load(),
		PreRasterCollections, PreRasterExcludePSCollections, PixelCollections, Stats.CollectionsFailed.load(),
		FPlatformTime::ToMilliseconds64(Stats.CollectionCycles.load()),
		GenericPrograms + Stats.GenericProgramsFailed.load(), Stats.GenericProgramsWithoutPixelShader.load(), Stats.GenericProgramsFailed.load(),
		FPlatformTime::ToMilliseconds64(Stats.GenericProgramCycles.load()));
	UE_LOGF(LogD3D12PipelineCreation, Log,
		"Stats: pixel partial programs skipped for unsupported input semantics %u",
		Stats.UnsupportedPixelShaderPartialsSkipped.load());

	TStringBuilder<512> Fallbacks;
	for (uint32 Index = 0; Index < (uint32)EPartialProgramFallback::Num; ++Index)
	{
		const uint32 Count = Stats.Fallbacks[Index].load();
		if (Count > 0)
		{
			Fallbacks.Appendf(TEXT(" %s=%u"), GetPartialProgramFallbackName((EPartialProgramFallback)Index), Count);
		}
	}
	UE_LOGF(LogD3D12PipelineCreation, Log, "Stats: classic-path fallbacks:%ls (root signature mismatches %u)",
		Fallbacks.Len() > 0 ? Fallbacks.ToString() : TEXT(" none"), Stats.RootSignatureMismatches.load());
}

static FAutoConsoleCommand CmdLogPartialProgramStats(
	TEXT("D3D12.PartialPrograms.LogStats"),
	TEXT("Logs the partial program, generic program and classic-path fallback counters."),
	FConsoleCommandDelegate::CreateStatic(&LogPartialProgramStats));

static void CountPartialProgramStateObject()
{
	if ((GPartialProgramStats.StateObjectsCreated.fetch_add(1) + 1) % PartialProgramStatsSummaryInterval == 0)
	{
		LogPartialProgramStats();
	}
}
#endif // D3D12_PARTIAL_PROGRAM_STATS

void RecordPartialProgramCollection(const wchar_t* ProgramName, const TCHAR* ShaderName, EShaderFrequency Frequency, EShaderPipelineUsageFlags Variant, HRESULT Result, uint64 DurationCycles)
{
#if D3D12_PARTIAL_PROGRAM_STATS
	if (SUCCEEDED(Result))
	{
		if (Frequency == SF_Pixel)
		{
			GPartialProgramStats.PixelCollectionsCreated.fetch_add(1);
		}
		else if (EnumHasAnyFlags(Variant, EShaderPipelineUsageFlags::SupportsNullPixelShader))
		{
			GPartialProgramStats.PreRasterExcludePSCollectionsCreated.fetch_add(1);
		}
		else
		{
			GPartialProgramStats.PreRasterCollectionsCreated.fetch_add(1);
		}
	}
	else
	{
		GPartialProgramStats.CollectionsFailed.fetch_add(1);
	}
	GPartialProgramStats.CollectionCycles.fetch_add(DurationCycles);

	UE_LOGF(LogD3D12PipelineCreation, Verbose, "Collection %ls %ls hr=0x%08X %.3f ms tid=%u name=%ls",
		ProgramName, GetShaderFrequencyString(Frequency, false), (uint32)Result, FPlatformTime::ToMilliseconds64(DurationCycles),
		FPlatformTLS::GetCurrentThreadId(), ShaderName);
	CountPartialProgramStateObject();
#endif
}

static void RecordGenericProgram(const wchar_t* ProgramName, bool bHasPixelShader, HRESULT Result, uint64 DurationCycles)
{
#if D3D12_PARTIAL_PROGRAM_STATS
	if (SUCCEEDED(Result))
	{
		GPartialProgramStats.GenericProgramsCreated.fetch_add(1);
		if (!bHasPixelShader)
		{
			GPartialProgramStats.GenericProgramsWithoutPixelShader.fetch_add(1);
		}
	}
	else
	{
		GPartialProgramStats.GenericProgramsFailed.fetch_add(1);
	}
	GPartialProgramStats.GenericProgramCycles.fetch_add(DurationCycles);

	UE_LOGF(LogD3D12PipelineCreation, Verbose, "Generic %ls hr=0x%08X %.3f ms tid=%u",
		ProgramName, (uint32)Result, FPlatformTime::ToMilliseconds64(DurationCycles), FPlatformTLS::GetCurrentThreadId());
	CountPartialProgramStateObject();
#endif
}

void RecordUnsupportedPixelShaderPartialProgram()
{
#if D3D12_PARTIAL_PROGRAM_STATS
	GPartialProgramStats.UnsupportedPixelShaderPartialsSkipped.fetch_add(1);
#endif
}

void RecordPartialProgramRootSignatureMismatch()
{
#if D3D12_PARTIAL_PROGRAM_STATS
	GPartialProgramStats.RootSignatureMismatches.fetch_add(1);
#endif
}

static void RecordPartialProgramFallback(EPartialProgramFallback Reason, const FD3D12LowLevelGraphicsPipelineStateDesc& Desc)
{
#if D3D12_PARTIAL_PROGRAM_STATS
	const uint32 PreviousCount = GPartialProgramStats.Fallbacks[(uint32)Reason].fetch_add(1);
	const ShaderBytecodeHash& PreRasterHash = Desc.UsesMeshShaders() ? Desc.MSHash : Desc.VSHash;

	// The first fallback of each reason is always visible; the rest only at Verbose.
	if (PreviousCount == 0)
	{
		UE_LOGF(LogD3D12PipelineCreation, Log, "Fallback %ls (first) %ls=%016llX PS=%016llX",
			GetPartialProgramFallbackName(Reason), Desc.UsesMeshShaders() ? TEXT("MS") : TEXT("VS"),
			PreRasterHash.Hash[0], Desc.PSHash.Hash[0]);
	}
	else
	{
		UE_LOGF(LogD3D12PipelineCreation, Verbose, "Fallback %ls %ls=%016llX PS=%016llX",
			GetPartialProgramFallbackName(Reason), Desc.UsesMeshShaders() ? TEXT("MS") : TEXT("VS"),
			PreRasterHash.Hash[0], Desc.PSHash.Hash[0]);
	}
#else
	if (Reason == EPartialProgramFallback::MissingCollection)
	{
		static bool bLoggedMissingCollection = false;
		if (!bLoggedMissingCollection)
		{
			bLoggedMissingCollection = true;
			UE_LOGF(LogD3D12RHI, Warning, "Partial program collection unavailable; using classic PSO path.");
		}
	}
	else if (Reason == EPartialProgramFallback::UnsupportedInputs)
	{
		static bool bLoggedUnsupportedInputs = false;
		if (!bLoggedUnsupportedInputs)
		{
			bLoggedUnsupportedInputs = true;
			UE_LOGF(LogD3D12RHI, Warning, "Partial program skipped for unsupported shader inputs; using classic PSO path.");
		}
	}
#endif
}

static bool IsSrc1BlendFactor(D3D12_BLEND Factor)
{
	return Factor == D3D12_BLEND_SRC1_COLOR || Factor == D3D12_BLEND_INV_SRC1_COLOR ||
		Factor == D3D12_BLEND_SRC1_ALPHA || Factor == D3D12_BLEND_INV_SRC1_ALPHA;
}

// Returns true if the state of a PSO allows the partial program / generic pipeline path. Only looks at the
// initializer, so the precache hash and PSO creation give the same answer for it. When false, OutReason says why
// (left at Num when partial programs are unsupported altogether).
static bool IsPartialProgramStateEligible(const FGraphicsPipelineStateInitializer& Initializer, EPartialProgramFallback& OutReason)
{
	OutReason = EPartialProgramFallback::Num;

	// Collections are only built against the static graphics root signatures.
	if (!GRHISupportsPartialPrograms || !FD3D12DynamicRHI::GetD3DRHI()->GetAdapter().UsesStaticGraphicsRootSignature())
	{
		return false;
	}

	const FBoundShaderStateInput& Shaders = Initializer.BoundShaderState;

	// A pre-rasterization partial program holds the amplification and mesh shader together, so per-shader
	// collections cannot cover AS + MS pairs.
	if (Shaders.GetAmplificationShader())
	{
		OutReason = EPartialProgramFallback::AmplificationShader;
		return false;
	}

	const FD3D12MeshShader* MS = static_cast<const FD3D12MeshShader*>(Shaders.GetMeshShader());
#if !D3D12_PARTIAL_PROGRAMS_SUPPORT_MESH_SHADERS
	if (MS)
	{
		OutReason = EPartialProgramFallback::MeshShader;
		return false;
	}
#endif

	const FD3D12VertexShader* VS = static_cast<const FD3D12VertexShader*>(Shaders.GetVertexShader());
	const FD3D12PixelShader* PS = static_cast<const FD3D12PixelShader*>(Shaders.GetPixelShader());
	if (!PS)
	{
		// Only vertex shaders tagged SupportsNullPixelShader have an ExcludePS variant; mesh shaders have none.
		if (MS || !VS || !EnumHasAnyFlags(VS->PipelineUsage, EShaderPipelineUsageFlags::SupportsNullPixelShader))
		{
			OutReason = EPartialProgramFallback::NoPixelShader;
			return false;
		}
	}
	else if (EnumHasAnyFlags(PS->GetFeatures(), FShaderCodeFeatures::PartialProgramUnsupportedInputSemantics))
	{
		OutReason = EPartialProgramFallback::UnsupportedInputs;
		return false;
	}

	// Only triangle topology is supported in the vertex-shader pre-raster partial.
	if (!MS && D3D12PrimitiveTypeToTopologyType(TranslatePrimitiveType(Initializer.PrimitiveType)) != D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE)
	{
		OutReason = EPartialProgramFallback::NonTriangleTopology;
		return false;
	}

	// Geometry shaders are not supported in partial programs.
	if (Shaders.GetGeometryShader())
	{
		OutReason = EPartialProgramFallback::GeometryShader;
		return false;
	}

	// The PS partial is compiled assuming default values for the code-gen-affecting fields, so non-default values
	// take the classic path. D3D12 defines dual-source blending as any SRC1 blend factor on an active render target.
	// LineRasterizationMode is only on D3D12_RASTERIZER_DESC2, which the RHI doesn't use, so it is always the default.
	if (Initializer.BlendState)
	{
		const D3D12_BLEND_DESC& BlendDesc = FD3D12DynamicRHI::ResourceCast(Initializer.BlendState)->Desc;
		if (BlendDesc.AlphaToCoverageEnable)
		{
			OutReason = EPartialProgramFallback::AlphaToCoverage;
			return false;
		}

		const uint32 NumRenderTargets = Initializer.ComputeNumValidRenderTargets();
		for (uint32 Index = 0; Index < NumRenderTargets; ++Index)
		{
			const D3D12_RENDER_TARGET_BLEND_DESC& RT = BlendDesc.RenderTarget[Index];
			if (RT.BlendEnable && (IsSrc1BlendFactor(RT.SrcBlend) || IsSrc1BlendFactor(RT.DestBlend) ||
				IsSrc1BlendFactor(RT.SrcBlendAlpha) || IsSrc1BlendFactor(RT.DestBlendAlpha)))
			{
				OutReason = EPartialProgramFallback::DualSourceBlend;
				return false;
			}
		}
	}

	if (Initializer.RasterizerState)
	{
		const D3D12_RASTERIZER_DESC& RasterizerDesc = FD3D12DynamicRHI::ResourceCast(Initializer.RasterizerState)->Desc;
		if (RasterizerDesc.ForcedSampleCount != 0)
		{
			OutReason = EPartialProgramFallback::ForcedSampleCount;
			return false;
		}
		if (RasterizerDesc.AntialiasedLineEnable)
		{
			OutReason = EPartialProgramFallback::AntialiasedLine;
			return false;
		}
	}

	return true;
}

// The generic program that links the collections adds no root signature of its own, so the collections are only
// usable when they were built with the root signature the PSO binds.
static bool DoPartialProgramRootSignaturesMatch(const FGraphicsPipelineStateInitializer& Initializer, const FD3D12RootSignature* RootSignature)
{
	const FBoundShaderStateInput& Shaders = Initializer.BoundShaderState;
	const FD3D12ShaderData* PreRaster = Shaders.GetMeshShader()
		? static_cast<const FD3D12ShaderData*>(static_cast<const FD3D12MeshShader*>(Shaders.GetMeshShader()))
		: static_cast<const FD3D12ShaderData*>(static_cast<const FD3D12VertexShader*>(Shaders.GetVertexShader()));
	const FD3D12PixelShader* PS = static_cast<const FD3D12PixelShader*>(Shaders.GetPixelShader());
	const FD3D12Adapter& Adapter = FD3D12DynamicRHI::GetD3DRHI()->GetAdapter();
	return PreRaster && GetPartialProgramRootSignature(Adapter, *PreRaster) == RootSignature
		&& (!PS || GetPartialProgramRootSignature(Adapter, *PS) == RootSignature);
}

void ResolvePartialProgramCollections(const FGraphicsPipelineStateInitializer& Initializer, const FD3D12RootSignature* RootSignature, FD3D12LowLevelGraphicsPipelineStateDesc& Desc)
{
	Desc.PreRasterPartial = nullptr;
	Desc.PSPartial = nullptr;
	if (!IsPartialProgramStateEligible(Initializer, Desc.PartialProgramFallback))
	{
		return;
	}

	if (!DoPartialProgramRootSignaturesMatch(Initializer, RootSignature))
	{
		RecordPartialProgramRootSignatureMismatch();
		// PSOs are created on multiple threads.
		static std::atomic<bool> bLoggedPartialRootSignatureMismatch = false;
		if (!bLoggedPartialRootSignatureMismatch.exchange(true, std::memory_order_relaxed))
		{
			UE_LOGF(LogD3D12RHI, Warning, "Partial program root signature does not match the PSO root signature; using classic PSO path.");
		}
		Desc.PartialProgramFallback = EPartialProgramFallback::MissingCollection;
		return;
	}

	// The RHI shaders are kept alive by the initializer, and their collections live as long as they do.
	const FBoundShaderStateInput& Shaders = Initializer.BoundShaderState;
	FD3D12PixelShader* PS = static_cast<FD3D12PixelShader*>(Shaders.GetPixelShader());
	if (FD3D12MeshShader* MS = static_cast<FD3D12MeshShader*>(Shaders.GetMeshShader()))
	{
		Desc.PreRasterPartial = GetOrCreatePartialStateObject(*MS, SF_Mesh);
	}
	else
	{
		FD3D12VertexShader* VS = static_cast<FD3D12VertexShader*>(Shaders.GetVertexShader());
		Desc.PreRasterPartial = GetOrCreatePartialStateObject(*VS, SF_Vertex, GetPreRasterPartialProgramVariant(PS != nullptr));
	}

	if (Desc.PreRasterPartial && PS)
	{
		Desc.PSPartial = GetOrCreatePartialStateObject(*PS, SF_Pixel);
	}

	// The generic program requires the pre-rasterization collection, plus the PS collection when a pixel shader is
	// bound; creation of one of them failed otherwise.
	if (!Desc.PreRasterPartial || (PS && !Desc.PSPartial))
	{
		Desc.PreRasterPartial = nullptr;
		Desc.PSPartial = nullptr;
		Desc.PartialProgramFallback = EPartialProgramFallback::MissingCollection;
	}
}

// Returns true if the PSO takes the partial program / generic pipeline path. When false the caller falls back to
// the classic CreatePipelineState path transparently and OutReason says why (left at Num when partial programs are
// unsupported altogether).
static bool CanUsePartialProgramPath(const FD3D12LowLevelGraphicsPipelineStateDesc& Desc, EPartialProgramFallback& OutReason)
{
	OutReason = Desc.PartialProgramFallback;
	return GRHISupportsPartialPrograms && Desc.PreRasterPartial != nullptr;
}

// Creates an EXECUTABLE state object by linking the pre-raster and pixel shader collections, or
// only the ExcludePS pre-raster collection when no pixel shader is bound.
bool FD3D12PipelineState::CreateGenericPipelineStateWrapper(
	FD3D12Adapter* Adapter,
	const GraphicsPipelineCreationArgs_POD* CreationArgs)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FD3D12PipelineState::CreateGenericPipelineStateWrapper);

	const FD3D12LowLevelGraphicsPipelineStateDesc& Desc = CreationArgs->Desc;
	const FD3D12_GRAPHICS_PIPELINE_STATE_DESC& PSODesc = Desc.Desc;

	// ResolvePartialProgramCollections guarantees PSPartial is set when a pixel shader is bound.
	const bool bHasPixelShader = (PSODesc.PS.BytecodeLength > 0);
	check(!bHasPixelShader || Desc.PSPartial);

	// Derive program names from bytecode hashes (Hash[0] is the partial program name hash).
	const ShaderBytecodeHash& PreRasterHash = Desc.UsesMeshShaders() ? Desc.MSHash : Desc.VSHash;
	const uint64 PSNameHash = bHasPixelShader ? Desc.PSHash.Hash[0] : 0;
	wchar_t PreRasterName[32], PSName[32], ProgramName[72];
	BuildPartialProgramName(PreRasterName, PreRasterHash.Hash[0], GetPreRasterPartialProgramVariant(bHasPixelShader));
	BuildPartialProgramName(PSName, PSNameHash, EShaderPipelineUsageFlags::None);
	FCStringWide::Sprintf(ProgramName, L"GP_%016llX_%016llX",
		PreRasterHash.Hash[0], PSNameHash);

	// Two collections plus variable state and the generic program.
	static constexpr uint32 MaxSubobjects = 12;
	D3D12_STATE_SUBOBJECT Subobjects[MaxSubobjects];
	uint32 NumSubobjects = 0;
	D3D12_INPUT_LAYOUT_DESC PartialInputLayout = {};

	D3D12_EXISTING_COLLECTION_DESC PreRasterCollection = {};
	PreRasterCollection.pExistingCollection = Desc.PreRasterPartial;
	PreRasterCollection.NumExports = 0;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_EXISTING_COLLECTION, &PreRasterCollection };

	// ---- PS partial collection ----
	D3D12_EXISTING_COLLECTION_DESC PSCollectionDesc = {};
	if (bHasPixelShader)
	{
		PSCollectionDesc.pExistingCollection = Desc.PSPartial;
		PSCollectionDesc.NumExports = 0;
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_EXISTING_COLLECTION, &PSCollectionDesc };
	}

	// ---- Variable state on the generic program ----
	// Each subobject is added to the top-level Subobjects array (so the state object contains
	// it) AND referenced by GenericProgram.ppSubobjects (so the linked program uses it).
	// Per the D3D12_GENERIC_PROGRAM_DESC spec: variable state subobjects are listed
	// in the generic program definition rather than via subobject associations.
	//
	const D3D12_STATE_SUBOBJECT* GenericSubobjectPtrs[12] = {};
	uint32 NumGenericSubobjects = 0;

	D3D12_BLEND_DESC BlendState = PSODesc.BlendState;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_BLEND, &BlendState };
	GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];

	// Use DEPTH_STENCIL1 to match FD3D12_GRAPHICS_PIPELINE_STATE_DESC::DepthStencilState.
	const D3D12_DEPTH_STENCIL_DESC1& DepthStencil = PSODesc.DepthStencilState;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1, &DepthStencil };
	GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];

	DXGI_FORMAT DSVFormat = PSODesc.DSVFormat;
	if (DSVFormat != DXGI_FORMAT_UNKNOWN)
	{
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, &DSVFormat };
		GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];
	}

	D3D12_RT_FORMAT_ARRAY RTFormats = PSODesc.RTFormatArray;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, &RTFormats };
	GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];

	DXGI_SAMPLE_DESC SampleDesc = PSODesc.SampleDesc;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_SAMPLE_DESC, &SampleDesc };
	GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];

	UINT SampleMask = PSODesc.SampleMask;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_SAMPLE_MASK, &SampleMask };
	GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];

	// D3D12_STATE_SUBOBJECT_TYPE_RASTERIZER expects D3D12_RASTERIZER_DESC2 (the only rasterizer
	// subobject type; CD3DX12_RASTERIZER_SUBOBJECT in d3dx12 stores DESC2). UE's PSO uses the
	// legacy D3D12_RASTERIZER_DESC, so convert here. IsPartialProgramStateEligible gates non-default
	// MultisampleEnable / AntialiasedLineEnable so LineRasterizationMode is always ALIASED.
	const D3D12_RASTERIZER_DESC& UERaster = PSODesc.RasterizerState;
	D3D12_RASTERIZER_DESC2 RasterizerDesc2 = {};
	RasterizerDesc2.FillMode              = UERaster.FillMode;
	RasterizerDesc2.CullMode              = UERaster.CullMode;
	RasterizerDesc2.FrontCounterClockwise = UERaster.FrontCounterClockwise;
	RasterizerDesc2.DepthBias             = static_cast<FLOAT>(UERaster.DepthBias); // INT -> FLOAT
	RasterizerDesc2.DepthBiasClamp        = UERaster.DepthBiasClamp;
	RasterizerDesc2.SlopeScaledDepthBias  = UERaster.SlopeScaledDepthBias;
	RasterizerDesc2.DepthClipEnable       = UERaster.DepthClipEnable;
	RasterizerDesc2.LineRasterizationMode = D3D12_LINE_RASTERIZATION_MODE_ALIASED;
	RasterizerDesc2.ForcedSampleCount     = UERaster.ForcedSampleCount;
	RasterizerDesc2.ConservativeRaster    = UERaster.ConservativeRaster;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_RASTERIZER, &RasterizerDesc2 };
	GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];

	if (!Desc.UsesMeshShaders())
	{
		PartialInputLayout = PSODesc.InputLayout;
		if (PartialInputLayout.NumElements == 0)
		{
			PartialInputLayout.pInputElementDescs = nullptr;
		}
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT, &PartialInputLayout };
		GenericSubobjectPtrs[NumGenericSubobjects++] = &Subobjects[NumSubobjects - 1];
	}

#if D3D12RHI_USE_EXPLICIT_PSDBS
	// Given to the executable as well as the collections: inheriting it from collections is not documented.
	ID3D12ShaderCacheSession1* const PSDBSession = GetDefaultExplicitPSDBSession(*Adapter, Desc.UsesES31Shaders());
	const D3D12_SHADER_CACHE_SESSION_SUBOBJECT_DESC PSDBDesc = { PSDBSession, D3D12_SHADER_CACHE_SESSION_SUBOBJECT_FLAG_NONE };
	if (PSDBSession != nullptr)
	{
		Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_PSDB, &PSDBDesc };
	}
#endif // D3D12RHI_USE_EXPLICIT_PSDBS

	// ---- Generic program ----
	const wchar_t* Exports[] = { PreRasterName, PSName };
	D3D12_GENERIC_PROGRAM_DESC GenericProgram = {};
	GenericProgram.ProgramName   = ProgramName;
	GenericProgram.NumExports    = bHasPixelShader ? 2 : 1;
	GenericProgram.pExports      = Exports;
	GenericProgram.NumSubobjects = NumGenericSubobjects;
	GenericProgram.ppSubobjects  = GenericSubobjectPtrs;
	Subobjects[NumSubobjects++] = { D3D12_STATE_SUBOBJECT_TYPE_GENERIC_PROGRAM, &GenericProgram };

	check(NumSubobjects <= MaxSubobjects);

	D3D12_STATE_OBJECT_DESC SODesc = {};
	SODesc.Type          = D3D12_STATE_OBJECT_TYPE_EXECUTABLE;
	SODesc.NumSubobjects = NumSubobjects;
	SODesc.pSubobjects   = Subobjects;

	ID3D12Device9* Device9 = Adapter->GetD3DDevice9();
	check(Device9);

	TRefCountPtr<ID3D12StateObject> NewStateObject;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(D3D12::CreateGenericStateObject);

		const uint64 StartCycles = FPlatformTime::Cycles64();
		const HRESULT HR = Device9->CreateStateObject(&SODesc, IID_PPV_ARGS(NewStateObject.GetInitReference()));
		RecordGenericProgram(ProgramName, bHasPixelShader, HR, FPlatformTime::Cycles64() - StartCycles);
		if (FAILED(HR))
		{
			UE_LOGF(LogD3D12RHI, Warning,
					"CreateGenericPipelineStateWrapper: CreateStateObject failed for collections (hr=0x%08X)",
					(uint32)HR);
			return false;
		}

#if !UE_BUILD_SHIPPING
		NewStateObject->SetName(ProgramName);
#endif
	}

	TRefCountPtr<ID3D12StateObjectProperties1> SOProps;
	if (FAILED(NewStateObject->QueryInterface(IID_PPV_ARGS(SOProps.GetInitReference()))))
	{
		UE_LOGF(LogD3D12RHI, Warning, "CreateGenericPipelineStateWrapper: QueryInterface for ID3D12StateObjectProperties1 failed");
		return false;
	}

	StateObject       = MoveTemp(NewStateObject);
	ProgramIdentifier = SOProps->GetProgramIdentifier(ProgramName);

	// A zero-initialised identifier means GetProgramIdentifier() couldn't find the name --
	// the EXECUTABLE was created but doesn't expose the program. SetProgram would silently
	// bind nothing and produce black output.
	if ((ProgramIdentifier.OpaqueData[0] | ProgramIdentifier.OpaqueData[1] |
		 ProgramIdentifier.OpaqueData[2] | ProgramIdentifier.OpaqueData[3]) == 0)
	{
		UE_LOGF(LogD3D12RHI, Warning,
			"CreateGenericPipelineStateWrapper: zero ProgramIdentifier returned for '%ls' -- falling back to classic path",
			ProgramName);
		StateObject.SafeRelease();
		ProgramIdentifier = {};
		return false;
	}

	return true;
}

#endif // D3D12_SUPPORTS_PARTIAL_PROGRAMS

static void CreateComputePipelineState(ID3D12PipelineState** PSO, FD3D12Adapter* Adapter, const ComputePipelineCreationArgs_POD* CreationArgs)
{
#if D3D12RHI_NEEDS_VENDOR_EXTENSIONS
	if (CreationArgs->Desc.HasVendorExtensions())
	{
		CreatePipelineStateWithExtensions(PSO, Adapter, CreationArgs, TArrayView<const FShaderCodeVendorExtension>(*CreationArgs->Desc.Extensions));
	}
	else
#endif // D3D12RHI_NEEDS_VENDOR_EXTENSIONS
	{
		CreatePipelineStateWrapper(PSO, Adapter, CreationArgs);
	}

#if !UE_BUILD_SHIPPING
	if (*PSO != nullptr)
	{
		const FString Name = FString::Printf(TEXT("ASD_CS_%s"), *TempGetDXILDigestForETW(CreationArgs->Desc.Desc.CS));
		(*PSO)->SetName(*Name);
	}
#endif
}

void FD3D12PipelineState::Create(const ComputePipelineCreationArgs& InCreationArgs)
{
	check(PipelineState.GetReference() == nullptr);
	const uint64 StartCycles = FPlatformTime::Cycles64();
	CreateComputePipelineState(PipelineState.GetInitReference(), GetParentAdapter(), &InCreationArgs.Args);
	RecordComputePipelineState(InCreationArgs.Args.Desc, PipelineState.GetReference() != nullptr, StartCycles, false);

	// Release store, and it must stay the last write in this function. Another thread may have
	// found this object in the low level cache and be spinning on InitState waiting for the
	// result; the release pairs with its acquire load to make PipelineState visible.
	InitState.store((PipelineState.GetReference() != nullptr) ? PSOInitState::Initialized : PSOInitState::CreationFailed, std::memory_order_release);
}

void FD3D12PipelineState::CreateAsync(const ComputePipelineCreationArgs& InCreationArgs)
{
	check(PipelineState.GetReference() == nullptr && Worker == nullptr);
	Worker = new FAsyncTask<FD3D12PipelineStateWorker>(GetParentAdapter(), InCreationArgs);
	if (Worker)
	{
		Worker->StartBackgroundTask();
	}
}

void FD3D12PipelineState::Create(const GraphicsPipelineCreationArgs& InCreationArgs)
{
	check(PipelineState.GetReference() == nullptr);

#if D3D12_SUPPORTS_PARTIAL_PROGRAMS
	// Try the partial program (generic pipeline) path first.
	// If it succeeds, StateObject + ProgramIdentifier are set (HasStateObject() returns true).
	// The classic PipelineState remains null in that case.
	EPartialProgramFallback FallbackReason = EPartialProgramFallback::Num;
	if (CanUsePartialProgramPath(InCreationArgs.Args.Desc, FallbackReason))
	{
		if (!CreateGenericPipelineStateWrapper(GetParentAdapter(), &InCreationArgs.Args))
		{
			FallbackReason = EPartialProgramFallback::GenericProgramFailed;
		}
		else
		{
			// Release store, sequenced after StateObject and ProgramIdentifier were assigned in
			// CreateGenericPipelineStateWrapper. A thread waiting on InitState pairs its acquire
			// load with this store and is then guaranteed to observe StateObject, which is the
			// only evidence that this PSO is valid -- PipelineState stays null on this path.
			InitState.store(PSOInitState::Initialized, std::memory_order_release);
			return;
		}
		// Fall through to classic path on failure.
	}
	if (FallbackReason != EPartialProgramFallback::Num)
	{
		RecordPartialProgramFallback(FallbackReason, InCreationArgs.Args.Desc);
	}
#endif

	const uint64 StartCycles = FPlatformTime::Cycles64();
	CreateGraphicsPipelineState(PipelineState.GetInitReference(), GetParentAdapter(), &InCreationArgs.Args);
	RecordClassicGraphicsPipelineState(InCreationArgs.Args.Desc, PipelineState.GetReference() != nullptr, StartCycles, false);

	// Release store, and it must stay the last write in this function -- see the compute overload.
	InitState.store((PipelineState.GetReference() != nullptr) ? PSOInitState::Initialized : PSOInitState::CreationFailed, std::memory_order_release);
}

void FD3D12PipelineState::CreateAsync(const GraphicsPipelineCreationArgs& InCreationArgs)
{
	check(PipelineState.GetReference() == nullptr && Worker == nullptr);
	Worker = new FAsyncTask<FD3D12PipelineStateWorker>(GetParentAdapter(), InCreationArgs);
	if (Worker)
	{
		Worker->StartBackgroundTask();
	}
}

void FD3D12PipelineStateWorker::DoWork()
{
	if (bIsGraphics)
	{
		// Async graphics PSO creation currently uses the classic path; partial-program support
		// remains on the synchronous creation path until collection lifetime is handled here.
#if D3D12_PARTIAL_PROGRAM_STATS
		EPartialProgramFallback FallbackReason = EPartialProgramFallback::Num;
		CanUsePartialProgramPath(CreationArgs.GraphicsArgs->Desc, FallbackReason);
		if (GRHISupportsPartialPrograms)
		{
			// Count eligible PSOs as AsyncCreation; ineligible ones keep their real reason.
			RecordPartialProgramFallback(FallbackReason == EPartialProgramFallback::Num ? EPartialProgramFallback::AsyncCreation : FallbackReason,
				CreationArgs.GraphicsArgs->Desc);
		}
#endif
		const uint64 StartCycles = FPlatformTime::Cycles64();
		CreateGraphicsPipelineState(PSO.GetInitReference(), GetParentAdapter(), CreationArgs.GraphicsArgs);
		RecordClassicGraphicsPipelineState(CreationArgs.GraphicsArgs->Desc, PSO.GetReference() != nullptr, StartCycles, true);
		CreationArgs.GraphicsArgs->Destroy();
		delete CreationArgs.GraphicsArgs;
	}
	else
	{
		const uint64 StartCycles = FPlatformTime::Cycles64();
		CreateComputePipelineState(PSO.GetInitReference(), GetParentAdapter(), CreationArgs.ComputeArgs);
		RecordComputePipelineState(CreationArgs.ComputeArgs->Desc, PSO.GetReference() != nullptr, StartCycles, true);
		CreationArgs.ComputeArgs->Destroy();
		delete CreationArgs.ComputeArgs;
	}
}
