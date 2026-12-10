// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CompilerContext.h"

#include "Commands/ASDToolCommands.h"
#include "Utils/ASDToolUtil.h"
#include "ASDFiles/SODBFile.h"
#include "Setup/ASDCompileJobList.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"

#ifndef D3D12_SUPPORTS_EXPLICIT_PSDBS
#define D3D12_SUPPORTS_EXPLICIT_PSDBS 0
#endif

namespace ASDTool
{

struct FCompilerFactoryHandle
{
	HMODULE Module = nullptr;
	ID3D12CompilerFactory* Factory = nullptr;
	PFN_D3D12_COMPILER_CREATE_FACTORY CreateFactory = nullptr;

	~FCompilerFactoryHandle()
	{
		if (Factory)
		{
			Factory->Release();
		}
		if (Module)
		{
			FreeLibrary(Module);
		}
	}
};

// DEFERRED: PluginDllPath comes from job-list JSON and lacks trusted-root validation;
// adding an allowlist requires a trust-policy decision.
static bool LoadCompilerFactory(
	const FString& CompilerDllPath,
	const FString& PluginDllPath,
	FCompilerFactoryHandle& OutHandle,
	FString& OutError)
{
	OutHandle.Module = LoadLibrary(*CompilerDllPath);
	if (!OutHandle.Module)
	{
		OutError = FString::Printf(TEXT("LoadLibrary failed for: %ls"), *CompilerDllPath);
		return false;
	}

	OutHandle.CreateFactory = reinterpret_cast<PFN_D3D12_COMPILER_CREATE_FACTORY>(
		reinterpret_cast<void*>(GetProcAddress(OutHandle.Module, "D3D12CompilerCreateFactory")));
	if (!OutHandle.CreateFactory)
	{
		OutError = FString::Printf(TEXT("D3D12CompilerCreateFactory not exported from: %ls"), *CompilerDllPath);
		return false;
	}

	const HRESULT Hr = OutHandle.CreateFactory(*PluginDllPath, IID_PPV_ARGS(&OutHandle.Factory));
	if (FAILED(Hr) || !OutHandle.Factory)
	{
		OutError = FString::Printf(TEXT("D3D12CompilerCreateFactory failed for plugin '%ls': 0x%08X"),
			*PluginDllPath, Hr);
		return false;
	}
	return true;
}

// FCompilerContext -- self-contained holder for the in-process IHV compile pipeline
// (D3D12StateObjectCompiler.dll + factory + session + ID3D12Compiler). RAII; Initialize()
// is single-shot. Used by the compile kernel (RunCompileLoop), which the worker and debug command drive.

class FCompilerContext
{
public:
	FCompilerContext() = default;
	~FCompilerContext()
	{
		Shutdown();
	}

	FCompilerContext(const FCompilerContext&)            = delete;
	FCompilerContext& operator=(const FCompilerContext&) = delete;

	/** Load the compiler DLL, bind to the plugin, target (Family, ABI), open a session
	 *  writing to OutputPSDBPath. On failure, all partial resources are released and
	 *  OutError is populated. AdapterFamilyName matches EnumerateAdapterFamilies output. */
	bool Initialize(
		const FString&                CompilerDllPath,
		const FString&                PluginDllPath,
		const FString&                AdapterFamilyName,
		uint64                        ABIVersion,
		const FString&                OutputPSDBPath,
		const D3D12_APPLICATION_DESC& AppDesc,
		FString&                      OutError);

	/** Release in reverse order. Idempotent; safe to call multiple times. */
	void Shutdown();

	bool IsValid() const
	{
		return Compiler != nullptr;
	}

	// Public for the hot loop -- callers pass Compiler->CompilePipelineState() directly.
	ID3D12Compiler* Compiler = nullptr;

private:
	/** Phase A: Load the compiler DLL and create the ID3D12CompilerFactory. */
	bool CreateFactory(
		const FString& CompilerDllPath,
		const FString& PluginDllPath,
		FString& OutError);

	/** Phase B: Enumerate adapter families, create the compiler cache session, and
	 *  create the ID3D12Compiler. Requires Factory to have been created by CreateFactory. */
	bool CreateSession(
		const FString& AdapterFamilyName,
		uint64         ABIVersion,
		const FString& OutputPSDBPath,
		const D3D12_APPLICATION_DESC& AppDesc,
		FString& OutError);

	HMODULE                           CompilerModule    = nullptr;
	PFN_D3D12_COMPILER_CREATE_FACTORY CreateFactoryFunc = nullptr;
	ID3D12CompilerFactory*            Factory           = nullptr;
	ID3D12CompilerCacheSession*       Session           = nullptr;
};

bool FCompilerContext::Initialize(
	const FString&                CompilerDllPath,
	const FString&                PluginDllPath,
	const FString&                AdapterFamilyName,
	uint64                        ABIVersion,
	const FString&                OutputPSDBPath,
	const D3D12_APPLICATION_DESC& AppDesc,
	FString&                      OutError)
{
	OutError.Reset();

	if (CompilerModule || Compiler)
	{
		OutError = TEXT("FCompilerContext::Initialize called twice on the same context.");
		return false;
	}

	if (!CreateFactory(CompilerDllPath, PluginDllPath, OutError))
	{
		return false;
	}

	if (!CreateSession(AdapterFamilyName, ABIVersion, OutputPSDBPath, AppDesc, OutError))
	{
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------------------
// CreateFactory -- Phase A: load the compiler DLL and create the ID3D12CompilerFactory.
//--------------------------------------------------------------------------------------------------

bool FCompilerContext::CreateFactory(
	const FString& CompilerDllPath,
	const FString& PluginDllPath,
	FString& OutError)
{
	FCompilerFactoryHandle FactoryHandle;
	if (!LoadCompilerFactory(CompilerDllPath, PluginDllPath, FactoryHandle, OutError))
	{
		Shutdown();
		return false;
	}

	CompilerModule = FactoryHandle.Module;
	FactoryHandle.Module = nullptr;
	CreateFactoryFunc = FactoryHandle.CreateFactory;
	Factory = FactoryHandle.Factory;
	FactoryHandle.Factory = nullptr;

	return true;
}

//--------------------------------------------------------------------------------------------------
// FindAdapterFamilyIndex -- resolve the plugin family name to the factory target index used by
// both profile-version queries and compiler-cache sessions.
//--------------------------------------------------------------------------------------------------

static bool FindAdapterFamilyIndex(
	ID3D12CompilerFactory& Factory,
	const FString& AdapterFamilyName,
	UINT& OutAdapterFamilyIndex)
{
	for (UINT i = 0; ; ++i)
	{
		D3D12_ADAPTER_FAMILY AdapterFamily = {};
		if (FAILED(Factory.EnumerateAdapterFamilies(i, &AdapterFamily)))
		{
			break;
		}
		if (FString(AdapterFamily.szAdapterFamily) == AdapterFamilyName)
		{
			OutAdapterFamilyIndex = i;
			return true;
		}
	}
	return false;
}

//--------------------------------------------------------------------------------------------------
// CreateSession -- Phase B: enumerate adapter families, open a compiler cache session, and
// create the ID3D12Compiler. Factory must have been created by CreateFactory first.
//--------------------------------------------------------------------------------------------------

bool FCompilerContext::CreateSession(
	const FString& AdapterFamilyName,
	uint64         ABIVersion,
	const FString& OutputPSDBPath,
	const D3D12_APPLICATION_DESC& AppDesc,
	FString& OutError)
{
	UINT AdapterFamilyIndex = UINT_MAX;
	if (!FindAdapterFamilyIndex(*Factory, AdapterFamilyName, AdapterFamilyIndex))
	{
		OutError = FString::Printf(TEXT("Adapter family '%ls' not found in the plugin."),
			*AdapterFamilyName);
		Shutdown();
		return false;
	}

	D3D12_COMPILER_DATABASE_PATH DbPath = {};
	DbPath.Types = D3D12_COMPILER_VALUE_TYPE_FLAGS_OBJECT_CODE | D3D12_COMPILER_VALUE_TYPE_FLAGS_METADATA;
	DbPath.pPath = *OutputPSDBPath;

	D3D12_COMPILER_TARGET Target = {};
	Target.AdapterFamilyIndex = AdapterFamilyIndex;
	Target.ABIVersion         = ABIVersion;

	{
		const HRESULT Hr = Factory->CreateCompilerCacheSession(&DbPath, 1, &Target, &AppDesc, IID_PPV_ARGS(&Session));
		if (FAILED(Hr) || !Session)
		{
			OutError = FString::Printf(TEXT("CreateCompilerCacheSession failed: 0x%08X"), Hr);
			Shutdown();
			return false;
		}
	}

	{
		const HRESULT Hr = Factory->CreateCompiler(Session, IID_PPV_ARGS(&Compiler));
		if (FAILED(Hr) || !Compiler)
		{
			OutError = FString::Printf(TEXT("CreateCompiler failed: 0x%08X"), Hr);
			Shutdown();
			return false;
		}
	}

	return true;
}

void FCompilerContext::Shutdown()
{
	if (Compiler)
	{
		Compiler->Release();
		Compiler = nullptr;
	}
	if (Session)
	{
		Session->Release();
		Session = nullptr;
	}
	if (Factory)
	{
		Factory->Release();
		Factory = nullptr;
	}
	if (CompilerModule)
	{
		FreeLibrary(CompilerModule);
		CompilerModule = nullptr;
	}
	CreateFactoryFunc = nullptr;
}

bool QueryApplicationProfileVersion(
	const ASDCore::FASDCompileJobItem& Job,
	const ASDCore::FApplicationDesc& AppDesc,
	uint64& OutProfileVersion,
	FString& OutError,
	uint64* OutCompilerVersion)
{
	OutProfileVersion = 0;
	if (OutCompilerVersion != nullptr)
	{
		*OutCompilerVersion = 0;
	}
	OutError.Reset();

	const FString CompilerDllPath = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.dll"));
	if (CompilerDllPath.IsEmpty())
	{
		OutError = TEXT("D3D12StateObjectCompiler.dll not found in AgilitySDK directories.");
		return false;
	}

	FCompilerFactoryHandle FactoryHandle;
	if (!LoadCompilerFactory(CompilerDllPath, Job.PluginDLL, FactoryHandle, OutError))
	{
		return false;
	}

	ID3D12CompilerFactory* Factory = FactoryHandle.Factory;

	D3D12_COMPILER_TARGET Target = {};
	Target.ABIVersion = Job.ABI;
	if (!FindAdapterFamilyIndex(*Factory, Job.AdapterFamily, Target.AdapterFamilyIndex))
	{
		OutError = FString::Printf(TEXT("Adapter family '%ls' not found in the plugin."), *Job.AdapterFamily);
		return false;
	}

	if (OutCompilerVersion != nullptr)
	{
		D3D12_VERSION_NUMBER CompilerVersion = {};
		const HRESULT VersionHr = Factory->EnumerateAdapterFamilyCompilerVersion(Target.AdapterFamilyIndex, &CompilerVersion);
		if (SUCCEEDED(VersionHr))
		{
			*OutCompilerVersion = CompilerVersion.Version;
		}
		else
		{
			UE_LOGF(LogASDTool, Warning, "EnumerateAdapterFamilyCompilerVersion failed for '%ls': 0x%08X; writing compiler version 0",
				*Job.AdapterFamily, VersionHr);
		}
	}

	D3D12_APPLICATION_DESC D3D12AppDesc = {};
	D3D12AppDesc.pExeFilename = *AppDesc.ExeFilename;
	D3D12AppDesc.pName = *AppDesc.AppName;
	D3D12AppDesc.Version.Version = AppDesc.AppVersion;
	D3D12AppDesc.pEngineName = *AppDesc.EngineName;
	D3D12AppDesc.EngineVersion.Version = AppDesc.EngineVersion;

	D3D12_VERSION_NUMBER ProfileVersion = {};
	const HRESULT Hr = Factory->GetApplicationProfileVersion(&Target, &D3D12AppDesc, &ProfileVersion);
	if (FAILED(Hr))
	{
		OutError = FString::Printf(TEXT("GetApplicationProfileVersion failed: 0x%08X"), Hr);
	}
	else
	{
		OutProfileVersion = ProfileVersion.Version;
	}

	return SUCCEEDED(Hr);
}

//--------------------------------------------------------------------------------------------------
// SetupCompilerContext (internal) -- locate the AgilitySDK compiler DLL, fill
// D3D12_APPLICATION_DESC from AppDesc, and initialize the compiler context.
//--------------------------------------------------------------------------------------------------

static bool SetupCompilerContext(
	FCompilerContext&                     Ctx,
	const ASDCore::FASDCompileJobItem&    Job,
	const ASDCore::FApplicationDesc&      AppDesc,
	const FString&                        OutputPSDBPath,
	FString&                              OutError)
{
	const FString CompilerDllPath = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.dll"));
	if (CompilerDllPath.IsEmpty())
	{
		OutError = TEXT("D3D12StateObjectCompiler.dll not found in AgilitySDK directories.");
		return false;
	}

	D3D12_APPLICATION_DESC D3D12AppDesc = {};
	D3D12AppDesc.pExeFilename = *AppDesc.ExeFilename;
	D3D12AppDesc.pName        = *AppDesc.AppName;
	D3D12AppDesc.Version.Version = AppDesc.AppVersion;
	D3D12AppDesc.pEngineName  = *AppDesc.EngineName;
	D3D12AppDesc.EngineVersion.Version = AppDesc.EngineVersion;

	return Ctx.Initialize(CompilerDllPath, Job.PluginDLL, Job.AdapterFamily, Job.ABI,
		OutputPSDBPath, D3D12AppDesc, OutError);
}

//--------------------------------------------------------------------------------------------------
// FArrayItemSource
//--------------------------------------------------------------------------------------------------

FArrayItemSource::FArrayItemSource(const TArray<FSODBEntry>& InEntries, TConstArrayView<int32> InIndices)
	: Entries(InEntries)
	, Indices(InIndices)
{
}

FArrayItemSource::~FArrayItemSource() = default;

bool FArrayItemSource::Next(FCompileItem& Out)
{
	if (Cursor >= Indices.Num())
	{
		return false;
	}

	const int32       EntryIndex = Indices[Cursor];
	const FSODBEntry& Entry      = Entries[EntryIndex];

	++Cursor;

	Out = {};
	Out.SourceIndex = EntryIndex;
	Out.SourceEntry = &Entry;
	Out.Version     = Entry.Version;
	Out.GroupKey.pKey    = Entry.Key.GetData();
	Out.GroupKey.KeySize = Entry.Key.Num();

	if (Entry.EntryType == ESODBEntryType::Partial)
	{
		// A descriptor that cannot be built stays empty, so the loop reports this key as malformed
		// input and moves on instead of ending the whole batch.
		Out.Type = ECompileItemType::StateObject;
		PartialBuilder = MakeUnique<FPartialProgramDesc>();
		if (PartialBuilder->Build(Entry))
		{
			Out.StateObjectDesc = PartialBuilder->GetDesc();
		}
	}
	else
	{
		Out.Type       = ECompileItemType::PipelineState;
		Out.StreamDesc = Entry.GetDesc();
	}

	return true;
}

bool IsTransientCompileHResult(int32 Hr)
{
	// Memory exhaustion surfaces under several Win32 codes; all of them must retry, not publish as omitted.
	return Hr == static_cast<int32>(E_OUTOFMEMORY)
		|| Hr == static_cast<int32>(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_MEMORY))
		|| Hr == static_cast<int32>(HRESULT_FROM_WIN32(ERROR_COMMITMENT_LIMIT));
}

bool TryParseCompileOutcome(const FString& Token, ECompileOutcome& OutOutcome)
{
	if (Token == TEXT("unsupported"))
	{
		OutOutcome = ECompileOutcome::SkippedUnsupported;
		return true;
	}
	if (Token == TEXT("malformed"))
	{
		OutOutcome = ECompileOutcome::MalformedInput;
		return true;
	}
	if (Token == TEXT("success"))
	{
		OutOutcome = ECompileOutcome::Succeeded;
		return true;
	}
	if (Token == TEXT("compiler_failure"))
	{
		OutOutcome = ECompileOutcome::CompilerFailure;
		return true;
	}
	return false;
}

const TCHAR* CompileOutcomeToString(ECompileOutcome Outcome)
{
	switch (Outcome)
	{
		case ECompileOutcome::Succeeded:
			return TEXT("success");
		case ECompileOutcome::SkippedUnsupported:
			return TEXT("unsupported");
		case ECompileOutcome::MalformedInput:
			return TEXT("malformed");
		case ECompileOutcome::CompilerFailure:
		default:
			return TEXT("compiler_failure");
	}
}

//--------------------------------------------------------------------------------------------------
// RunCompileLoop
//--------------------------------------------------------------------------------------------------

FCompileLoopStats RunCompileLoop(
	ICompileItemSource&                           Source,
	const ASDCore::FASDCompileJobItem&            Job,
	const ASDCore::FApplicationDesc&              AppDesc,
	const FString&                                OutputPSDBPath,
	TFunctionRef<void(int32, HRESULT, ECompileOutcome)> OnResult,
	bool                                          bDebug,
	FString&                                      OutError)
{
	FCompileLoopStats Stats;

	// Ensure the directory the compiler session writes its PSDB into exists.
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutputPSDBPath), /*Tree=*/true);

	// Optional D3D12 debug layer pass per PSO (repro/debugging workflows). Initialized before the
	// compiler session so its debug-layer device precedes any IHV plugin device.
	FPSODebugCompiler DebugCompiler;
	if (bDebug && !DebugCompiler.Init())
	{
		UE_LOGF(LogASDTool, Warning, "  [CompileKernel] Debug layer init failed; continuing without it.");
	}
	const bool bDebugReady = bDebug && DebugCompiler.IsReady();

	// Set up the in-process compiler session. On failure OutError is populated and the
	// caller decides how to surface it (in-process log vs cross-process .err sentinel).
	FCompilerContext Ctx;
	if (!SetupCompilerContext(Ctx, Job, AppDesc, OutputPSDBPath, OutError))
	{
		return Stats;
	}

	// Explicit-PSDB-capable Agility SDKs report unsupported targets with DXGI_ERROR_UNSUPPORTED.
	auto ClassifyCompileResult = [](HRESULT Hr)
	{
		if (SUCCEEDED(Hr))
		{
			return ECompileOutcome::Succeeded;
		}

#if D3D12_SUPPORTS_EXPLICIT_PSDBS
		if (Hr == DXGI_ERROR_UNSUPPORTED)
#else
		if (Hr == E_INVALIDARG)
#endif
		{
			return ECompileOutcome::SkippedUnsupported;
		}

		return ECompileOutcome::CompilerFailure;
	};

	FCompileItem Item;
	while (Source.Next(Item))
	{
		HRESULT CompileHr = E_FAIL;
		ECompileOutcome Outcome = ECompileOutcome::CompilerFailure;

		if (Item.Type == ECompileItemType::StateObject)
		{
			if (Item.StateObjectDesc.NumSubobjects == 0 || Item.StateObjectDesc.pSubobjects == nullptr)
			{
				// The source could not rebuild the partial-program descriptor: an ASD input failure.
				CompileHr = E_INVALIDARG;
				Outcome = ECompileOutcome::MalformedInput;
			}
			else
			{
				ID3D12CompilerStateObject* CompilerStateObject = nullptr;
				CompileHr = Ctx.Compiler->CompileStateObject(
					&Item.GroupKey, Item.Version, &Item.StateObjectDesc,
					IID_PPV_ARGS(&CompilerStateObject));
				if (CompilerStateObject)
				{
					CompilerStateObject->Release();
				}
				Outcome = ClassifyCompileResult(CompileHr);
			}
		}
		else if (Item.StreamDesc.SizeInBytes == 0 || Item.StreamDesc.pPipelineStateSubobjectStream == nullptr)
		{
			// Empty/malformed stream (SharedView BuildStreamForCompile returned false).
			// Keep this distinct from compiler-returned E_INVALIDARG: this is an ASD input failure.
			CompileHr = E_INVALIDARG;
			Outcome = ECompileOutcome::MalformedInput;
		}
		else
		{
			CompileHr = Ctx.Compiler->CompilePipelineState(
				&Item.GroupKey, Item.Version, &Item.StreamDesc);
			Outcome = ClassifyCompileResult(CompileHr);
		}

		OnResult(Item.SourceIndex, CompileHr, Outcome);

		switch (Outcome)
		{
			case ECompileOutcome::Succeeded:
				++Stats.NumOk;
				break;
			case ECompileOutcome::SkippedUnsupported:
				++Stats.NumSkippedUnsupported;
				break;
			case ECompileOutcome::MalformedInput:
				++Stats.NumMalformed;
				break;
			case ECompileOutcome::CompilerFailure:
			default:
				++Stats.NumFailed;
				break;
		}

		if (bDebugReady)
		{
			const FString Label = FString::Printf(TEXT("PSO_%d"), Item.SourceIndex);
			if (Item.Type == ECompileItemType::StateObject && Item.SourceEntry != nullptr)
			{
				DebugCompiler.CompileStateObject(*Item.SourceEntry, Label);
			}
			else if (Item.Type == ECompileItemType::PipelineState)
			{
				// Reconstruct a TArray<uint8> from the stream pointer+size for the debug layer
				// API. The copy happens only in debug mode, which is slow already.
				const uint8* Bytes = static_cast<const uint8*>(Item.StreamDesc.pPipelineStateSubobjectStream);
				const int32  Len   = static_cast<int32>(Item.StreamDesc.SizeInBytes);
				TArray<uint8> StreamBuf(Bytes, Len);
				DebugCompiler.Compile(StreamBuf, Label);
			}
		}
	}

	// The orchestration caller finalizes the database after all compiler handles close.
	Ctx.Shutdown();

	return Stats;
}

} // namespace ASDTool
