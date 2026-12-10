// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SODBFile.h"
#include "Commands/ASDToolCommands.h"   // LogASDTool
#include "ASDCompression.h"
#include "ASDUtils.h"
#include "Utils/ASDToolUtil.h"
#include "Utils/ASDSqlUtils.h"

#include "Async/ParallelFor.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/SecureHash.h"

#include <atomic>

namespace ASDTool
{

#if defined(__ID3D12StateObjectDatabase1_FWD_DEFINED__)
	#define ASD_HAS_SODB_V2 1
#else
	#define ASD_HAS_SODB_V2 0
#endif

//--------------------------------------------------------------------------------------------------
// FSODBGroup
//--------------------------------------------------------------------------------------------------

bool FSODBGroup::Contains(const FShaderHash& Hash) const
{
	return WantedHashes.Contains(Hash);
}

bool FSODBGroup::DeduplicateAndMark(const FShaderHash& Hash)
{
	{
		FReadScopeLock ReadLock(WrittenLock);
		if (WrittenHashes.Contains(Hash))
		{
			return false;
		}
	}
	{
		FWriteScopeLock WriteLock(WrittenLock);
		WrittenHashes.Add(Hash);
	}
	return true;
}

bool FSODBGroup::AddEntry(FSODBEntry&& Entry)
{
	const FShaderHash Hash = Entry.GetKeyAsHash();

	if (!DeduplicateAndMark(Hash))
	{
		return false;
	}

	// Accumulate raw shader bytecode total across all populated stages (graphics: VS+PS+GS+MS+AS, compute: CS).
	int64 TotalBytes = 0;
	for (const TArray<uint8>& Stage : Entry.StageDXBC)
	{
		TotalBytes += Stage.Num();
	}
	FPlatformAtomics::InterlockedAdd(&TotalDXILBytes, TotalBytes);

	{
		FScopeLock Lock(&EntriesLock);
		CollectedEntries.Add(MoveTemp(Entry));
	}

	return true;
}

//--------------------------------------------------------------------------------------------------
// CheckEntryStreamPointers
// Verify that every shader subobject in Entry.StreamData has pShaderBytecode pointing into
// the matching Entry.StageDXBC[stage] buffer. Catches lifetime bugs where the stream was built
// referencing buffers other than the entry's (the cause of an earlier D3D12-write corruption bug).
//--------------------------------------------------------------------------------------------------

void CheckEntryStreamPointers(const FSODBEntry& Entry)
{
#if DO_CHECK
	ForEachPSOSubobject(Entry.StreamData, [&Entry](D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Type, const void* Payload, SIZE_T) -> bool
	{
		auto Verify = [&](EShaderFrequency Freq)
		{
			const D3D12_SHADER_BYTECODE* SB = static_cast<const D3D12_SHADER_BYTECODE*>(Payload);
			checkf(SB->pShaderBytecode == Entry.StageDXBC[Freq].GetData(),
				TEXT("FSODBEntry stream pShaderBytecode (0x%p) does not point into entry-owned StageDXBC[%d] (0x%p)"),
				SB->pShaderBytecode, (int32)Freq, Entry.StageDXBC[Freq].GetData());
		};
		switch (Type)
		{
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
				Verify(SF_Vertex);
				break;
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
				Verify(SF_Pixel);
				break;
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
				Verify(SF_Geometry);
				break;
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS:
				Verify(SF_Mesh);
				break;
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS:
				Verify(SF_Amplification);
				break;
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS:
				Verify(SF_Compute);
				break;
			default:
				break;
		}
		return true;
	});
#endif
}

//--------------------------------------------------------------------------------------------------
// BuildComputeEntryStream
//--------------------------------------------------------------------------------------------------

void BuildComputeEntryStream(FSODBEntry& Entry, ID3DBlob* RootSigBlob)
{
	Entry.EntryType = ESODBEntryType::Compute;
	Entry.RootSigBlob = RootSigBlob;
	BuildComputePipelineStateStream(
		RootSigBlob ? RootSigBlob->GetBufferPointer() : nullptr,
		RootSigBlob ? RootSigBlob->GetBufferSize()    : 0,
		Entry.StageDXBC[SF_Compute],
		Entry.StreamData);
	CheckEntryStreamPointers(Entry);
}

//--------------------------------------------------------------------------------------------------
// BuildGraphicsEntryStream
//--------------------------------------------------------------------------------------------------

bool BuildGraphicsEntryStream(FSODBEntry& Entry, ID3DBlob* RootSigBlob)
{
	Entry.EntryType = ESODBEntryType::Graphics;
	Entry.RootSigBlob = RootSigBlob;

	TArrayView<const uint8> StageViews[SF_NumGraphicsFrequencies];
	for (int32 s = 0; s < SF_NumGraphicsFrequencies; ++s)
	{
		StageViews[s] = Entry.StageDXBC[s];
	}

	if (!BuildGraphicsPipelineStateStream(
			Entry.GraphicsState,
			RootSigBlob ? RootSigBlob->GetBufferPointer() : nullptr,
			RootSigBlob ? RootSigBlob->GetBufferSize()    : 0,
			StageViews,
			Entry.StreamData))
	{
		return false;
	}

	// Append INPUT_LAYOUT now that Entry.InputElements is in stable storage (lives with the entry).
	AppendInputLayoutSubobject(Entry.StreamData, Entry.InputElements);

	CheckEntryStreamPointers(Entry);
	return true;
}

//--------------------------------------------------------------------------------------------------
// FSODBFactory
//--------------------------------------------------------------------------------------------------

FSODBFactory::~FSODBFactory()
{
	if (Factory)
	{
		Factory->Release();
		Factory = nullptr;
	}
	if (D3D12Module)
	{
		FreeLibrary(D3D12Module);
		D3D12Module = nullptr;
	}
}

static bool IsRunningUnderWine()
{
	const HMODULE NtDll = GetModuleHandleW(L"ntdll.dll");
	return NtDll && GetProcAddress(NtDll, "wine_get_version");
}

// Wine loads its builtin d3d12core.dll in place of any native DLL with that name, even when given a
// full path, and its D3D12GetInterface is an unimplemented stub (e.g. on Linux UBA agents). A copy
// under a name Wine does not know is loaded as the native DLL. Keep one copy per process so concurrent
// factories can load it, then remove it when the application exits.
static FCriticalSection GD3D12CoreLoadPathMutex;
static FString GD3D12CoreTempCopyPath;

static void CleanupD3D12CoreTempCopy()
{
	FString TempCopyPath;
	{
		FScopeLock Lock(&GD3D12CoreLoadPathMutex);
		TempCopyPath = MoveTemp(GD3D12CoreTempCopyPath);
	}

	if (!TempCopyPath.IsEmpty()
		&& !IFileManager::Get().Delete(*TempCopyPath, /*RequireExists=*/false, /*EvenReadOnly=*/true, /*Quiet=*/true))
	{
		UE_LOGF(LogASDTool, Warning, "Could not remove the Wine D3D12Core copy '%ls' at process exit", *TempCopyPath);
	}
}

static FString GetD3D12CoreLoadPath(const FString& D3D12CorePath)
{
	if (!IsRunningUnderWine())
	{
		return D3D12CorePath;
	}

	FScopeLock Lock(&GD3D12CoreLoadPathMutex);
	if (!GD3D12CoreTempCopyPath.IsEmpty())
	{
		return GD3D12CoreTempCopyPath;
	}

	const FString CopyPath = FPaths::Combine(FPlatformProcess::UserTempDir(),
		FString::Printf(TEXT("ASD_D3D12Core_%s.dll"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	if (IFileManager::Get().Copy(*CopyPath, *D3D12CorePath) != COPY_OK)
	{
		UE_LOGF(LogASDTool, Error, "Failed to copy D3D12Core.dll to '%ls' for loading under Wine.", *CopyPath);
		return FString();
	}

	GD3D12CoreTempCopyPath = CopyPath;
	FCoreDelegates::OnExit.AddStatic(&CleanupD3D12CoreTempCopy);
	return GD3D12CoreTempCopyPath;
}

bool FSODBFactory::Initialize()
{
	const FString D3D12CorePath = FindAgilitySDKFile(TEXT("D3D12Core.dll"));
	if (D3D12CorePath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "D3D12Core.dll not found in AgilitySDK directories. Ensure Agility SDK 1.618+ is available.");
		return false;
	}

	const FString LoadPath = GetD3D12CoreLoadPath(D3D12CorePath);
	if (LoadPath.IsEmpty())
	{
		return false;
	}

	D3D12Module = LoadLibrary(*LoadPath);
	if (!D3D12Module)
	{
		UE_LOGF(LogASDTool, Error, "Failed to load D3D12Core.dll from: %ls", *LoadPath);
		return false;
	}

	auto GetInterfaceFunc = reinterpret_cast<PFN_D3D12_GET_INTERFACE>(reinterpret_cast<void*>(GetProcAddress(D3D12Module, "D3D12GetInterface")));
	if (!GetInterfaceFunc)
	{
		UE_LOGF(LogASDTool, Error, "D3D12GetInterface not found in D3D12Core.dll");
		FreeLibrary(D3D12Module);
		D3D12Module = nullptr;
		return false;
	}

	HRESULT hr = GetInterfaceFunc(CLSID_D3D12StateObjectFactory, IID_PPV_ARGS(&Factory));
	if (FAILED(hr) || !Factory)
	{
		UE_LOGF(LogASDTool, Error, "Failed to create ID3D12StateObjectDatabaseFactory: 0x%08X", hr);
		FreeLibrary(D3D12Module);
		D3D12Module = nullptr;
		return false;
	}

	return true;
}

ID3D12StateObjectDatabase* FSODBFactory::CreateDatabase(const FString& Path, bool bReadOnly)
{
	ID3D12StateObjectDatabase* Database = nullptr;
	const D3D12_STATE_OBJECT_DATABASE_FLAGS Flags = bReadOnly
		? D3D12_STATE_OBJECT_DATABASE_FLAG_READ_ONLY
		: D3D12_STATE_OBJECT_DATABASE_FLAG_NONE;

#if ASD_HAS_SODB_V2
	// Fresh SODBs have little rollback data. DELETE mode avoids writing new pages
	// to a WAL and then copying them into the main file during checkpoint. A read-only
	// open must keep the default journal mode: the runtime rejects READ_ONLY combined
	// with an explicit journal mode with E_INVALIDARG, as changing it needs write access.
	TRefCountPtr<ID3D12StateObjectDatabaseFactory1> Factory1;
	if (SUCCEEDED(Factory->QueryInterface(IID_PPV_ARGS(Factory1.GetInitReference()))) && Factory1)
	{
		D3D12_STATE_OBJECT_DATABASE_DESC Desc = {};
		Desc.Flags = Flags;
		Desc.JournalMode = bReadOnly ? D3D12_JOURNAL_MODE_DEFAULT : D3D12_JOURNAL_MODE_DELETE;
		Desc.BusyTimeoutMs = 0;

		const HRESULT HrV2 = Factory1->CreateStateObjectDatabaseFromFile1(*Path, &Desc, nullptr, IID_PPV_ARGS(&Database));
		if (SUCCEEDED(HrV2) && Database)
		{
			return Database;
		}

		// Only the v1 call below logs, so without this the v2 failure is invisible and the reported
		// HRESULT describes the fallback instead of the path that was actually attempted first.
		UE_LOGF(LogASDTool, Warning, "CreateStateObjectDatabaseFromFile1 failed for '%ls': 0x%08X -- falling back to v1",
			*Path, HrV2);

		Database = nullptr;
	}
#endif

	HRESULT hr = Factory->CreateStateObjectDatabaseFromFile(
		*Path,
		Flags,
		IID_PPV_ARGS(&Database));

	if (FAILED(hr) || !Database)
	{
		UE_LOGF(LogASDTool, Error, "Failed to %ls SODB file '%ls': 0x%08X", bReadOnly ? TEXT("open") : TEXT("create"), *Path, hr);
		return nullptr;
	}

	return Database;
}

//--------------------------------------------------------------------------------------------------
// FD3D12SODBFile
//--------------------------------------------------------------------------------------------------

FD3D12SODBFile::~FD3D12SODBFile()
{
	Close();
}

bool FD3D12SODBFile::Open(const FString& Path, ESODBOpenMode Mode)
{
	FilePath = Path;

	if (!Factory)
	{
		UE_LOGF(LogASDTool, Error, "FD3D12SODBFile::Open  -- no factory set. Call SetFactory() before Open().");
		return false;
	}

	// CreateDatabase opens an existing file instead of replacing it, so enforce the same OpenMode
	// contract as FSqlSODBFile::Open here.
	if (Mode == ESODBOpenMode::Write && FPaths::FileExists(Path) && !IFileManager::Get().Delete(*Path))
	{
		UE_LOGF(LogASDTool, Error, "FD3D12SODBFile::Open: cannot delete existing SODB: %ls", *Path);
		return false;
	}
	if (Mode == ESODBOpenMode::WriteExisting && !FPaths::FileExists(Path))
	{
		UE_LOGF(LogASDTool, Error, "FD3D12SODBFile::Open: WriteExisting but file is missing: %ls", *Path);
		return false;
	}

	Database = Factory->CreateDatabase(Path, Mode == ESODBOpenMode::Read);
	return Database != nullptr;
}

bool FD3D12SODBFile::ReadApplicationDesc(ASDCore::FApplicationDesc& OutDesc, FString& OutError)
{
	OutDesc = ASDCore::FApplicationDesc();
	OutError.Reset();
	if (!Database)
	{
		OutError = TEXT("Reading SODB identity requires an open database.");
		return false;
	}

	struct FReadContext
	{
		ASDCore::FApplicationDesc Identity;
		int32 NumDescriptions = 0;
	};
	FReadContext Context;
	const HRESULT Result = Database->GetApplicationDesc(
		[](const D3D12_APPLICATION_DESC* Description, void* UserContext)
		{
			FReadContext& ReadContext = *static_cast<FReadContext*>(UserContext);
			++ReadContext.NumDescriptions;
			if (Description)
			{
				// The API owns the descriptor strings; copy them before the callback returns.
				ReadContext.Identity.ExeFilename = Description->pExeFilename ? Description->pExeFilename : TEXT("");
				ReadContext.Identity.AppName = Description->pName ? Description->pName : TEXT("");
				ReadContext.Identity.EngineName = Description->pEngineName ? Description->pEngineName : TEXT("");
				ReadContext.Identity.AppVersion = Description->Version.Version;
				ReadContext.Identity.EngineVersion = Description->EngineVersion.Version;
			}
		}, &Context);
	if (FAILED(Result))
	{
		OutError = FString::Printf(TEXT("Cannot read application identity from SODB '%s': 0x%08X."), *FilePath, Result);
		return false;
	}
	if (Context.NumDescriptions != 1
		|| Context.Identity.ExeFilename.TrimStartAndEnd().IsEmpty()
		|| Context.Identity.AppName.TrimStartAndEnd().IsEmpty()
		|| Context.Identity.EngineName.TrimStartAndEnd().IsEmpty())
	{
		OutError = FString::Printf(TEXT("SODB '%s' must contain one application identity with nonblank executable, application and engine names."), *FilePath);
		return false;
	}
	OutDesc = MoveTemp(Context.Identity);
	return true;
}

void FD3D12SODBFile::SetApplicationDesc(const D3D12_APPLICATION_DESC& AppDesc)
{
	if (Database)
	{
		Database->SetApplicationDesc(&AppDesc);
	}
}

#if ASD_HAS_SODB_V2

static bool WriteEntriesV2(
	ID3D12StateObjectDatabase1* DatabaseV2,
	const TArray<FSODBEntry>& Entries,
	volatile int64& WriteCycles)
{
	HRESULT TransactionHr = DatabaseV2->BeginTransaction(D3D12_TRANSACTION_TYPE_DEFERRED);
	if (FAILED(TransactionHr))
	{
		UE_LOGF(LogASDTool, Error, "BeginTransaction failed (hr=0x%08X)", TransactionHr);
		return false;
	}

	bool bAllSucceeded = true;
	for (const FSODBEntry& Entry : Entries)
	{
		TArray<D3D12_DATABASE_GROUP_KEY> GroupKeys;
		TArray<UINT> GroupVersions;
		GroupKeys.Add({ Entry.Key.GetData(), (UINT)Entry.Key.Num() });
		GroupVersions.Add(Entry.Version);

		// Partial programs are state objects, not pipeline states: they must go through
		// StoreStateObjectDesc1. Routing them to StorePipelineStateDesc1 fails with E_INVALIDARG.
		const int64 StartTime = FPlatformTime::Cycles64();
		HRESULT StoreHr = S_OK;
		if (Entry.EntryType == ESODBEntryType::Partial)
		{
			FPartialProgramDesc PartialProgram;
			if (!PartialProgram.Build(Entry))
			{
				StoreHr = E_INVALIDARG;
			}
			else
			{
				const D3D12_STATE_OBJECT_DESC StateObjectDesc = PartialProgram.GetDesc();
				StoreHr = DatabaseV2->StoreStateObjectDesc1(
					GroupKeys.GetData(),
					GroupVersions.GetData(),
					(UINT)GroupKeys.Num(),
					&StateObjectDesc,
					nullptr,
					nullptr,
					nullptr);
			}
		}
		else
		{
			D3D12_PIPELINE_STATE_STREAM_DESC StreamDesc = Entry.GetDesc();
			StoreHr = DatabaseV2->StorePipelineStateDesc1(
				GroupKeys.GetData(),
				GroupVersions.GetData(),
				(UINT)GroupKeys.Num(),
				&StreamDesc);
		}
		FPlatformAtomics::InterlockedAdd(&WriteCycles, FPlatformTime::Cycles64() - StartTime);

		if (FAILED(StoreHr) && StoreHr != DXGI_ERROR_ALREADY_EXISTS)
		{
			bAllSucceeded = false;
			const TCHAR* EntryKind = Entry.EntryType == ESODBEntryType::Partial
				? TEXT("partial program")
				: (Entry.EntryType == ESODBEntryType::Graphics ? TEXT("graphics") : TEXT("compute"));
			UE_LOGF(LogASDTool, Warning, "SODB store failed (hr=0x%08X) for %ls entry key=%ls",
				StoreHr,
				EntryKind,
				*FString::FromHexBlob(Entry.Key.GetData(), Entry.Key.Num()));
		}
	}

	if (bAllSucceeded)
	{
		TransactionHr = DatabaseV2->CommitTransaction();
		if (FAILED(TransactionHr))
		{
			UE_LOGF(LogASDTool, Error, "CommitTransaction failed (hr=0x%08X)", TransactionHr);
			const HRESULT RollbackHr = DatabaseV2->RollbackTransaction();
			if (FAILED(RollbackHr))
			{
				UE_LOGF(LogASDTool, Error, "RollbackTransaction after commit failure also failed (hr=0x%08X)", RollbackHr);
			}
			bAllSucceeded = false;
		}
	}
	else
	{
		const HRESULT RollbackHr = DatabaseV2->RollbackTransaction();
		if (FAILED(RollbackHr))
		{
			UE_LOGF(LogASDTool, Error, "RollbackTransaction failed (hr=0x%08X)", RollbackHr);
		}
	}

	return bAllSucceeded;
}

#endif

bool FD3D12SODBFile::WriteEntries(const TArray<FSODBEntry>& Entries)
{
	if (!Database)
	{
		return false;
	}

#if ASD_HAS_SODB_V2
	// Batched transaction write via the V2 interface when the runtime provides it.
	TRefCountPtr<ID3D12StateObjectDatabase1> DatabaseV2;
	if (SUCCEEDED(Database->QueryInterface(IID_PPV_ARGS(DatabaseV2.GetInitReference()))) && DatabaseV2)
	{
		return WriteEntriesV2(DatabaseV2, Entries, WriteCycles);
	}
#endif

	bool bAllSucceeded = true;
	for (const FSODBEntry& Entry : Entries)
	{
		// Partial programs can only be stored through ID3D12StateObjectDatabase1. Reaching here means
		// the runtime did not provide it, so fail instead of using the V1 store.
		if (Entry.EntryType == ESODBEntryType::Partial)
		{
			bAllSucceeded = false;
			UE_LOGF(LogASDTool, Error, "Partial program entry key=%ls requires ID3D12StateObjectDatabase1, which the runtime did not provide",
				*FString::FromHexBlob(Entry.Key.GetData(), Entry.Key.Num()));
			continue;
		}

		int64 StartTime = FPlatformTime::Cycles64();
		D3D12_PIPELINE_STATE_STREAM_DESC StreamDesc = Entry.GetDesc();
		HRESULT hr = Database->StorePipelineStateDesc(
			Entry.Key.GetData(), Entry.Key.Num(),
			Entry.Version,
			&StreamDesc);
		FPlatformAtomics::InterlockedAdd(&WriteCycles, FPlatformTime::Cycles64() - StartTime);

		if (FAILED(hr))
		{
			bAllSucceeded = false;
			UE_LOGF(LogASDTool, Warning, "StorePipelineStateDesc failed (hr=0x%08X) for %s PSO key=%ls",
				hr,
				Entry.EntryType == ESODBEntryType::Graphics ? "graphics" : "compute",
				*FString::FromHexBlob(Entry.Key.GetData(), Entry.Key.Num()));
		}
	}

	return bAllSucceeded;
}

#if ASD_HAS_SODB_V2

struct FSODBApiReadContext
{
	ID3D12StateObjectDatabase1* Database = nullptr;
	TArray<FSODBEntry>* OutEntries = nullptr;
	bool bFailed = false;
};

static bool ReadPipelineStateDesc(
	const D3D12_PIPELINE_STATE_STREAM_DESC& Desc,
	FSODBEntry& Entry)
{
	Entry.RootSigData.Reset();
	Entry.InputElements.Reset();
	for (int32 Stage = 0; Stage < SF_NumStandardFrequencies; ++Stage)
	{
		Entry.StageDXBC[Stage].Reset();
	}

	bool bHasComputeShader = false;
	bool bHasGraphicsShader = false;

	// Desc points into API-owned memory. Parse it synchronously, copying every pointer-bearing
	// payload before the FindPipelineStateDesc1 callback returns.
	bool bParseFailed = false;
	ForEachPSOSubobject(Desc, [&](D3D12_PIPELINE_STATE_SUBOBJECT_TYPE Type, const void* Payload, SIZE_T) -> bool
	{
		switch (Type)
		{
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS:
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS:
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS:
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS:
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS:
			{
				const D3D12_SHADER_BYTECODE& Bytecode = *static_cast<const D3D12_SHADER_BYTECODE*>(Payload);
				if (!Bytecode.pShaderBytecode || Bytecode.BytecodeLength == 0)
				{
					break;
				}

				if (Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS ||
					Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS)
				{
					UE_LOGF(LogASDTool, Warning, "Unsupported populated tessellation shader stage %d in SODB read", (int32)Type);
					bParseFailed = true;
					return false;
				}

				if (Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS)
				{
					Entry.StageDXBC[SF_Compute].Append(static_cast<const uint8*>(Bytecode.pShaderBytecode), Bytecode.BytecodeLength);
					bHasComputeShader = true;
				}
				else if (Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS)
				{
					Entry.StageDXBC[SF_Vertex].Append(static_cast<const uint8*>(Bytecode.pShaderBytecode), Bytecode.BytecodeLength);
					bHasGraphicsShader = true;
				}
				else if (Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS)
				{
					Entry.StageDXBC[SF_Pixel].Append(static_cast<const uint8*>(Bytecode.pShaderBytecode), Bytecode.BytecodeLength);
					bHasGraphicsShader = true;
				}
				else if (Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS)
				{
					Entry.StageDXBC[SF_Geometry].Append(static_cast<const uint8*>(Bytecode.pShaderBytecode), Bytecode.BytecodeLength);
					bHasGraphicsShader = true;
				}
				else if (Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS)
				{
					Entry.StageDXBC[SF_Mesh].Append(static_cast<const uint8*>(Bytecode.pShaderBytecode), Bytecode.BytecodeLength);
					bHasGraphicsShader = true;
				}
				else if (Type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS)
				{
					Entry.StageDXBC[SF_Amplification].Append(static_cast<const uint8*>(Bytecode.pShaderBytecode), Bytecode.BytecodeLength);
					bHasGraphicsShader = true;
				}
				else
				{
					UE_LOGF(LogASDTool, Warning, "Unsupported populated shader stage %d in SODB read", (int32)Type);
					bParseFailed = true;
					return false;
				}
				break;
			}
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SERIALIZED_ROOT_SIGNATURE:
			{
				const D3D12_SERIALIZED_ROOT_SIGNATURE_DESC& RootSignature = *static_cast<const D3D12_SERIALIZED_ROOT_SIGNATURE_DESC*>(Payload);
				if (RootSignature.pSerializedBlob && RootSignature.SerializedBlobSizeInBytes > 0)
				{
					Entry.RootSigData.Append(static_cast<const uint8*>(RootSignature.pSerializedBlob), RootSignature.SerializedBlobSizeInBytes);
				}
				break;
			}
			case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT:
			{
				const D3D12_INPUT_LAYOUT_DESC& InputLayout = *static_cast<const D3D12_INPUT_LAYOUT_DESC*>(Payload);
				if (InputLayout.NumElements > 0 && !InputLayout.pInputElementDescs)
				{
					UE_LOGF(LogASDTool, Warning, "SODB input layout has elements but no descriptors");
					bParseFailed = true;
					return false;
				}
				Entry.InputElements.SetNum(InputLayout.NumElements);
				for (UINT Index = 0; Index < InputLayout.NumElements; ++Index)
				{
					Entry.InputElements[Index] = InputLayout.pInputElementDescs[Index];
					if (!Entry.InputElements[Index].SemanticName ||
						FCStringAnsi::Strcmp(Entry.InputElements[Index].SemanticName, kAssumedInputSemanticName) != 0)
					{
						UE_LOGF(LogASDTool, Warning, "Unexpected SODB input semantic name");
						bParseFailed = true;
						return false;
					}
					Entry.InputElements[Index].SemanticName = kAssumedInputSemanticName;
				}
				break;
			}
			default:
				break;
		}
		return true;
	});
	if (bParseFailed)
	{
		return false;
	}

	if (bHasGraphicsShader)
	{
		Entry.EntryType = ESODBEntryType::Graphics;
		if (!ReadBackGraphicsPSOState(Desc, Entry.GraphicsState))
		{
			return false;
		}
		TArrayView<const uint8> StageViews[SF_NumGraphicsFrequencies];
		for (int32 Stage = 0; Stage < SF_NumGraphicsFrequencies; ++Stage)
		{
			StageViews[Stage] = Entry.StageDXBC[Stage];
		}
		if (!BuildGraphicsPipelineStateStream(Entry.GraphicsState, Entry.RootSigData.GetData(), Entry.RootSigData.Num(), StageViews, Entry.StreamData))
		{
			return false;
		}
		AppendInputLayoutSubobject(Entry.StreamData, Entry.InputElements);
	}
	else if (bHasComputeShader)
	{
		Entry.EntryType = ESODBEntryType::Compute;
		BuildComputePipelineStateStream(Entry.RootSigData.GetData(), Entry.RootSigData.Num(), Entry.StageDXBC[SF_Compute], Entry.StreamData);
	}
	else
	{
		return false;
	}

	CheckEntryStreamPointers(Entry);
	return true;
}

static void __stdcall OnFindPipelineStateDesc(
	const D3D12_DATABASE_GROUP_KEY*,
	const UINT*,
	UINT,
	const D3D12_DATABASE_PIPELINE_STATE_KEY*,
	const D3D12_PIPELINE_STATE_STREAM_DESC* Desc,
	void* UserContext)
{
	FSODBApiReadContext* Context = static_cast<FSODBApiReadContext*>(UserContext);
	FSODBEntry& Entry = Context->OutEntries->Last();
	if (!Desc || Desc->SizeInBytes == 0 || !Desc->pPipelineStateSubobjectStream)
	{
		Context->bFailed = true;
		return;
	}

	Entry.StreamData.SetNumUninitialized(Desc->SizeInBytes);
	FMemory::Memcpy(Entry.StreamData.GetData(), Desc->pPipelineStateSubobjectStream, Desc->SizeInBytes);
	if (!ReadPipelineStateDesc(*Desc, Entry))
	{
		Context->bFailed = true;
	}
}

static bool ReadStateObjectDesc(
	const D3D12_STATE_OBJECT_DESC& Desc,
	FSODBEntry& Entry)
{
	if (Desc.Type != D3D12_STATE_OBJECT_TYPE_COLLECTION || Desc.pSubobjects == nullptr)
	{
		return false;
	}

	// The DXIL library subobject can precede the partial-program subobject, so determine the
	// stage before copying the library bytecode into the stage-specific entry buffer.
	for (UINT SubobjectIndex = 0; SubobjectIndex < Desc.NumSubobjects; ++SubobjectIndex)
	{
		const D3D12_STATE_SUBOBJECT& Subobject = Desc.pSubobjects[SubobjectIndex];
		if (Subobject.Type == D3D12_STATE_SUBOBJECT_TYPE_PARTIAL_GRAPHICS_PROGRAM)
		{
			const D3D12_PARTIAL_GRAPHICS_PROGRAM_DESC* Partial = static_cast<const D3D12_PARTIAL_GRAPHICS_PROGRAM_DESC*>(Subobject.pDesc);
			if (Partial == nullptr)
			{
				return false;
			}
			Entry.PartialProgramName = Partial->ProgramName ? Partial->ProgramName : L"";
			Entry.PartialProgramType = ESODBPartialProgramType::Pixel;
			if (Partial->ProgramType == D3D12_PARTIAL_GRAPHICS_PROGRAM_TYPE_PRERASTERIZATION_SHADER)
			{
				// Vertex programs always carry a topology subobject (FPartialProgramDesc::Build); mesh programs never do.
				// Scan the collection's own subobject list rather than following the partial desc's pointers.
				bool bHasTopology = false;
				for (UINT TopologySubobjectIndex = 0; TopologySubobjectIndex < Desc.NumSubobjects; ++TopologySubobjectIndex)
				{
					if (Desc.pSubobjects[TopologySubobjectIndex].Type == D3D12_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY)
					{
						bHasTopology = true;
						break;
					}
				}
				Entry.PartialProgramType = bHasTopology ? ESODBPartialProgramType::Vertex : ESODBPartialProgramType::Mesh;
			}
			break;
		}
	}

	for (UINT SubobjectIndex = 0; SubobjectIndex < Desc.NumSubobjects; ++SubobjectIndex)
	{
		const D3D12_STATE_SUBOBJECT& Subobject = Desc.pSubobjects[SubobjectIndex];
		switch (Subobject.Type)
		{
		case D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY:
		{
			const D3D12_DXIL_LIBRARY_DESC* Library = static_cast<const D3D12_DXIL_LIBRARY_DESC*>(Subobject.pDesc);
			if (Library && Library->DXILLibrary.pShaderBytecode && Library->DXILLibrary.BytecodeLength > 0)
			{
				if (Library->DXILLibrary.BytecodeLength > MAX_int32)
				{
					return false;
				}
				const int32 Frequency = GetPartialProgramFrequency(Entry.PartialProgramType);
				Entry.StageDXBC[Frequency].SetNumUninitialized((int32)Library->DXILLibrary.BytecodeLength);
				FMemory::Memcpy(Entry.StageDXBC[Frequency].GetData(), Library->DXILLibrary.pShaderBytecode, Library->DXILLibrary.BytecodeLength);
				if (Library->NumExports > 0 && Library->pExports && Library->pExports[0].ExportToRename)
				{
					Entry.PartialExportName = Library->pExports[0].ExportToRename;
				}
			}
			break;
		}
		case D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_SERIALIZED_ROOT_SIGNATURE:
		{
			const D3D12_GLOBAL_SERIALIZED_ROOT_SIGNATURE* RootSignature = static_cast<const D3D12_GLOBAL_SERIALIZED_ROOT_SIGNATURE*>(Subobject.pDesc);
			if (RootSignature && RootSignature->Desc.pSerializedBlob && RootSignature->Desc.SerializedBlobSizeInBytes > 0)
			{
				if (RootSignature->Desc.SerializedBlobSizeInBytes > MAX_int32)
				{
					return false;
				}
				Entry.RootSigData.SetNumUninitialized((int32)RootSignature->Desc.SerializedBlobSizeInBytes);
				FMemory::Memcpy(Entry.RootSigData.GetData(), RootSignature->Desc.pSerializedBlob, RootSignature->Desc.SerializedBlobSizeInBytes);
			}
			break;
		}
		case D3D12_STATE_SUBOBJECT_TYPE_PARTIAL_GRAPHICS_PROGRAM:
		{
			const D3D12_PARTIAL_GRAPHICS_PROGRAM_DESC* Partial = static_cast<const D3D12_PARTIAL_GRAPHICS_PROGRAM_DESC*>(Subobject.pDesc);
			if (Partial && Partial->NumExports > 0 && Partial->pExports && Partial->pExports[0])
			{
				// The partial descriptor names the RENAMED export (EX_<hash>); the DXIL library
				// carries the original entry point via ExportToRename. Rebuilding needs the
				// original, so this is only a fallback when the library did not supply one --
				// overwriting here makes Build() rename a symbol absent from the DXIL.
				if (Entry.PartialExportName.IsEmpty())
				{
					Entry.PartialExportName = Partial->pExports[0];
				}
			}
			break;
		}
		case D3D12_STATE_SUBOBJECT_TYPE_PRERASTERIZATION_SHADERS_PARTIAL_PROGRAM_FIELDS:
		{
			const D3D12_PRERASTERIZATION_SHADERS_PARTIAL_PROGRAM_FIELDS_DESC* Fields = static_cast<const D3D12_PRERASTERIZATION_SHADERS_PARTIAL_PROGRAM_FIELDS_DESC*>(Subobject.pDesc);
			if (Fields && IsPreRasterPartialProgram(Entry.PartialProgramType))
			{
				Entry.PartialProgramVariant |= GetPartialProgramVariantFromPreRasterFields(*Fields);
			}
			break;
		}
		default:
			break;
		}
	}

	Entry.EntryType = (!Entry.PartialProgramName.IsEmpty() &&
		!Entry.StageDXBC[GetPartialProgramFrequency(Entry.PartialProgramType)].IsEmpty())
		? ESODBEntryType::Partial
		: ESODBEntryType::Graphics;
	return Entry.EntryType == ESODBEntryType::Partial;
}

static void __stdcall OnFindStateObjectDesc1(
	const D3D12_DATABASE_GROUP_KEY*,
	const UINT*,
	UINT,
	const D3D12_DATABASE_STATE_OBJECT_KEY*,
	const D3D12_STATE_OBJECT_DESC* Desc,
	const D3D12_DATABASE_STATE_OBJECT_KEY*,
	const D3D12_DATABASE_GROUP_KEY*,
	void* UserContext)
{
	FSODBApiReadContext* Context = static_cast<FSODBApiReadContext*>(UserContext);
	FSODBEntry& Entry = Context->OutEntries->Last();
	if (!Desc)
	{
		UE_LOGF(LogASDTool, Warning, "D3D12 state-object read returned a null descriptor.");
		Context->bFailed = true;
	}
	else if (!ReadStateObjectDesc(*Desc, Entry))
	{
		UE_LOGF(LogASDTool, Warning, "D3D12 state-object read returned an unsupported or empty descriptor (type=%d, subobjects=%d).",
			(int32)Desc->Type, (int32)Desc->NumSubobjects);
		Context->bFailed = true;
	}
}

static BOOL __stdcall OnEnumerateStateObject(
	const D3D12_DATABASE_GROUP_KEY* GroupKeys,
	const UINT* GroupVersions,
	UINT NumGroupKeys,
	const D3D12_DATABASE_STATE_OBJECT_KEY* StateObjectKey,
	void* UserContext)
{
	FSODBApiReadContext* Context = static_cast<FSODBApiReadContext*>(UserContext);
	FSODBEntry& Entry = Context->OutEntries->AddDefaulted_GetRef();
	Entry.EntryType = ESODBEntryType::Partial;
	if (NumGroupKeys > 0 && GroupKeys[0].pKey && GroupKeys[0].KeySize > 0)
	{
		Entry.Key.Append(static_cast<const uint8*>(GroupKeys[0].pKey), GroupKeys[0].KeySize);
		Entry.Version = GroupVersions ? GroupVersions[0] : 0;
	}

	const HRESULT FindHr = Context->Database->FindStateObjectDesc1(
		nullptr,
		StateObjectKey,
		D3D12_FIND_STATE_OBJECT_DESC_FLAG_NO_GROUPS,
		OnFindStateObjectDesc1,
		nullptr,
		nullptr,
		nullptr,
		Context);
	if (FAILED(FindHr))
	{
		Context->bFailed = true;
		return 0;
	}
	return Context->bFailed ? 0 : 1;
}

static BOOL __stdcall OnEnumeratePipelineState(
	const D3D12_DATABASE_GROUP_KEY* GroupKeys,
	const UINT* GroupVersions,
	UINT NumGroupKeys,
	const D3D12_DATABASE_PIPELINE_STATE_KEY* PipelineStateKey,
	void* UserContext)
{
	FSODBApiReadContext* Context = static_cast<FSODBApiReadContext*>(UserContext);
	FSODBEntry& Entry = Context->OutEntries->AddDefaulted_GetRef();
	if (NumGroupKeys > 0 && GroupKeys[0].pKey && GroupKeys[0].KeySize > 0)
	{
		Entry.Key.Append(static_cast<const uint8*>(GroupKeys[0].pKey), GroupKeys[0].KeySize);
		Entry.Version = GroupVersions ? GroupVersions[0] : 0;
	}

	const HRESULT FindHr = Context->Database->FindPipelineStateDesc1(
		nullptr,
		PipelineStateKey,
		D3D12_FIND_PIPELINE_STATE_DESC_FLAG_NO_GROUPS,
		OnFindPipelineStateDesc,
		nullptr,
		nullptr,
		Context);
	if (FAILED(FindHr))
	{
		Context->bFailed = true;
		return 0;
	}
	return Context->bFailed ? 0 : 1;
}

#endif

bool FD3D12SODBFile::ReadEntries(TArray<FSODBEntry>& OutEntries)
{
	if (!Database)
	{
		return false;
	}

#if ASD_HAS_SODB_V2
	TRefCountPtr<ID3D12StateObjectDatabase1> DatabaseV2;
	if (SUCCEEDED(Database->QueryInterface(IID_PPV_ARGS(DatabaseV2.GetInitReference()))) && DatabaseV2)
	{
		TArray<FSODBEntry> ApiEntries;
		FSODBApiReadContext Context;
		Context.Database = DatabaseV2;
		Context.OutEntries = &ApiEntries;

		const HRESULT PipelineEnumerateHr = DatabaseV2->EnumeratePipelineStates(OnEnumeratePipelineState, &Context);
		const HRESULT StateObjectEnumerateHr = DatabaseV2->EnumerateStateObjects(OnEnumerateStateObject, &Context);
		if (SUCCEEDED(PipelineEnumerateHr) && SUCCEEDED(StateObjectEnumerateHr) && !Context.bFailed)
		{
			OutEntries.Append(MoveTemp(ApiEntries));
			UE_LOGF(LogASDTool, Verbose, "  Read %d entries from SODB via D3D12 API: %ls",
				OutEntries.Num(), *FPaths::GetCleanFilename(FilePath));
			return true;
		}

		UE_LOGF(LogASDTool, Warning,
			"D3D12 SODB read failed for '%ls' (pipeline=0x%08X state-object=0x%08X).",
			*FPaths::GetCleanFilename(FilePath), PipelineEnumerateHr, StateObjectEnumerateHr);
		return false;
	}
#endif

	// Enumerating entries needs the V2 interface; there is no V1 read path.
	UE_LOGF(LogASDTool, Error,
		"SODB read requires the D3D12 state-object database V2 interface: %ls",
		*FPaths::GetCleanFilename(FilePath));
	return false;
}

void FD3D12SODBFile::Close()
{
	if (Database)
	{
		Database->Release();
		Database = nullptr;
	}
}

double FD3D12SODBFile::GetWriteTimeSeconds() const
{
	return FPlatformTime::ToSeconds64(WriteCycles);
}

//--------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------

bool ReadSODBEntries(const FString& SODBPath, TArray<FSODBEntry>& OutEntries)
{
	const FString Filename = FPaths::GetCleanFilename(SODBPath);

	// SQLite reads from a path; decompress the SODB in place if it's still compressed. After
	// the first call the file on disk is uncompressed and subsequent calls are no-ops.
	if (!ASDCore::DecompressFileInPlace(SODBPath, ASDCore::SODBCompressedMagic))
	{
		return false;
	}

	// D3D12 API read path. Enabled only by default when the SODB V2 interface is available
	const bool bAllowD3D12ReadPath = (ASD_HAS_SODB_V2 != 0);
	if (bAllowD3D12ReadPath)
	{
		FSODBFactory Factory;
		if (Factory.Initialize())
		{
			FD3D12SODBFile SODBFile;
			SODBFile.SetFactory(&Factory);
			if (SODBFile.Open(SODBPath, ESODBOpenMode::Read))
			{
				const double StartTime = FPlatformTime::Seconds();
				if (SODBFile.ReadEntries(OutEntries))
				{
					UE_LOGF(LogASDTool, Verbose, "  Read %d entries via D3D12 API in %.3fs: %ls",
						OutEntries.Num(), FPlatformTime::Seconds() - StartTime, *Filename);
					SODBFile.Close();
					return true;
				}
				SODBFile.Close();
			}
		}
		UE_LOGF(LogASDTool, Warning, "D3D12 API read failed for '%ls', falling back to direct SQLite.", *Filename);
		OutEntries.Empty();
	}

	FSqlSODBFile DirectFile;
	if (!DirectFile.Open(SODBPath, ESODBOpenMode::Read))
	{
		UE_LOGF(LogASDTool, Error, "Failed to open SODB '%ls' for reading.", *SODBPath);
		return false;
	}

	const double StartTime = FPlatformTime::Seconds();
	if (!DirectFile.ReadEntries(OutEntries))
	{
		UE_LOGF(LogASDTool, Error, "Failed to read entries from SODB '%ls'.", *SODBPath);
		DirectFile.Close();
		return false;
	}

	UE_LOGF(LogASDTool, Verbose, "  Read %d entries via direct SQLite in %.3fs: %ls",
		OutEntries.Num(), FPlatformTime::Seconds() - StartTime, *Filename);
	DirectFile.Close();
	return true;
}

bool CreateEmptySODB(const FString& Path)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CreateEmptySODB);

	// The runtime would open an existing file instead of creating an empty one.
	if (IFileManager::Get().FileExists(*Path))
	{
		UE_LOGF(LogASDTool, Error, "CreateEmptySODB: '%ls' already exists", *Path);
		return false;
	}

	FSODBFactory Factory;
	if (!Factory.Initialize())
	{
		return false;
	}

	ID3D12StateObjectDatabase* Database = Factory.CreateDatabase(Path, /*bReadOnly=*/false);
	if (!Database)
	{
		return false;
	}
	Database->Release();
	return true;
}

bool WriteSODBEntries(const FString& Path, const TArray<FSODBEntry>& Entries, TConstArrayView<int32> Indices, bool bCompressed, ESODBOpenMode OpenMode)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WriteSODBEntries);

	TArray<FSODBEntry> Selected;
	Selected.Reserve(Indices.Num());
	bool bContainsPartialProgram = false;
	for (int32 Idx : Indices)
	{
		if (!Entries.IsValidIndex(Idx))
		{
			UE_LOGF(LogASDTool, Error, "WriteSODBEntries: Invalid entry index %d", Idx);
			return false;
		}
		Selected.Add(Entries[Idx]);
		bContainsPartialProgram |= Entries[Idx].EntryType == ESODBEntryType::Partial;
	}

	if (bContainsPartialProgram)
	{
		FSODBFactory Factory;
		if (!Factory.Initialize())
		{
			UE_LOGF(LogASDTool, Error,
				"WriteSODBEntries: D3D12 SODB API is required for partial programs.");
			return false;
		}

		FD3D12SODBFile D3D12File;
		D3D12File.SetFactory(&Factory);
		if (!D3D12File.Open(Path, OpenMode))
		{
			UE_LOGF(LogASDTool, Error, "WriteSODBEntries: Failed to open '%ls' for native writing", *Path);
			return false;
		}

		const bool bWriteSucceeded = D3D12File.WriteEntries(Selected) && D3D12File.FinalizeWrite();
		D3D12File.Close();
		return bWriteSucceeded;
	}

	FSqlSODBFile SqlFile;
	if (!SqlFile.Open(Path, OpenMode))
	{
		UE_LOGF(LogASDTool, Error, "WriteSODBEntries: Failed to open '%ls' for writing", *Path);
		return false;
	}

	const bool bWriteSucceeded = SqlFile.WriteEntries(Selected) && SqlFile.FinalizeWrite();
	SqlFile.Close();
	return bWriteSucceeded;
}

// ================================================================================================
// SplitBatches -- split indices into chunks of at most BatchSize.
// ================================================================================================

static TArray<TArray<int32>> SplitBatches(TArray<int32> Indices, int32 BatchSize)
{
	TArray<TArray<int32>> Batches;
	const int32 NumTotal = Indices.Num();
	if (NumTotal == 0)
	{
		return Batches;
	}

	const int32 NumBatches = FMath::DivideAndRoundUp(NumTotal, BatchSize);
	Batches.Reserve(NumBatches);

	int32 Start = 0;
	for (int32 BatchIndex = 0; BatchIndex < NumBatches; ++BatchIndex)
	{
		const int32 End = FMath::Min(Start + BatchSize, NumTotal);
		TArray<int32>& Batch = Batches.Emplace_GetRef();
		Batch.Append(Indices.GetData() + Start, End - Start);
		Start = End;
	}
	return Batches;
}

bool WriteSharedSODBSplit(
	const FString& ParentDir,
	const TArray<FSODBEntry>& SODBEntries,
	int32 BatchSize,
	FSharedSODBSplit& OutSplit)
{
	OutSplit = FSharedSODBSplit();
	if (SODBEntries.IsEmpty())
	{
		return true;
	}

	BatchSize = FMath::Max(1, BatchSize);

	TArray<int32> AllIndices;
	AllIndices.Reserve(SODBEntries.Num());
	for (int32 Index = 0; Index < SODBEntries.Num(); ++Index)
	{
		AllIndices.Add(Index);
	}

	OutSplit.Batches = SplitBatches(MoveTemp(AllIndices), BatchSize);
	const int32 NumBatches = OutSplit.Batches.Num();

	OutSplit.Dir = ParentDir
		/ FString::Printf(TEXT("sodb_split_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!IFileManager::Get().MakeDirectory(*OutSplit.Dir, /*Tree=*/true))
	{
		UE_LOGF(LogASDTool, Error, "  [UBA] Failed to create shared SODB split dir %ls", *OutSplit.Dir);
		OutSplit = FSharedSODBSplit();
		return false;
	}

	std::atomic<int32> NumWriteFailed{0};
	const double SplitStart = FPlatformTime::Seconds();

	// Reuse the identical schema for every batch. Finalize the empty template before copying it.
	const FString TemplatePath = OutSplit.Dir / TEXT("_schema.sodb");
	TArray<int32> EmptyIndices;
	if (!WriteSODBEntries(TemplatePath, SODBEntries, EmptyIndices))
	{
		UE_LOGF(LogASDTool, Error, "  [UBA] Failed to write shared SODB schema template %ls", *TemplatePath);
		IFileManager::Get().DeleteDirectory(*OutSplit.Dir, /*RequireExists=*/false, /*Tree=*/true);
		OutSplit = FSharedSODBSplit();
		return false;
	}

	ParallelFor(NumBatches, [&](int32 BatchIndex)
	{
		const FString BatchPath = OutSplit.Dir / FString::Printf(TEXT("batch_%d.sodb"), BatchIndex);
		if (IFileManager::Get().Copy(*BatchPath, *TemplatePath, /*bReplace=*/true, /*bEvenIfReadOnly=*/true) != COPY_OK)
		{
			UE_LOGF(LogASDTool, Error, "  [UBA] Failed to copy SODB schema template to %ls", *BatchPath);
			NumWriteFailed.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		if (!WriteSODBEntries(BatchPath, SODBEntries, OutSplit.Batches[BatchIndex], /*bCompressed=*/false, ESODBOpenMode::WriteExisting))
		{
			UE_LOGF(LogASDTool, Error, "  [UBA] Failed to write shared batch SODB %ls", *BatchPath);
			NumWriteFailed.fetch_add(1, std::memory_order_relaxed);
		}
	});
	IFileManager::Get().Delete(*TemplatePath);

	if (NumWriteFailed.load(std::memory_order_relaxed) > 0)
	{
		IFileManager::Get().DeleteDirectory(*OutSplit.Dir, /*RequireExists=*/false, /*Tree=*/true);
		OutSplit = FSharedSODBSplit();
		return false;
	}

	UE_LOGF(LogASDTool, Display, "  [UBA] Shared SODB split: %d batch(es) of up to %d PSOs in %.2fs -> %ls",
		NumBatches, BatchSize, FPlatformTime::Seconds() - SplitStart, *OutSplit.Dir);
	return true;
}

} // namespace ASDTool