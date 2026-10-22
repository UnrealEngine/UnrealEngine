// Copyright Epic Games, Inc. All Rights Reserved.

// SQLite-heavy implementation for SODB read/write (FSqlSODBFile) plus shared SQL helpers
// (SqlExec/SqlPrepare) used by both FSqlSODBFile and PSDBFile.cpp.

#include "ASDSqlUtils.h"
#include "Commands/ASDToolCommands.h"   // LogASDTool
#include "Utils/ASDD3D12Utils.h"

#include "Misc/Paths.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Misc/SecureHash.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"

#include "IncludeSQLite.h"

// The SODB schema must match the D3D12 runtime the compiler loads, which is the Agility SDK this
// tool is built against: the preview SDK (partial programs) writes schema v3 with the feature
// tables, the release SDK writes v2.
#define ASD_SQL_SODB_SCHEMA_V3 D3D12_SUPPORTS_PARTIAL_PROGRAMS

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Shared SQLite helpers (free functions). Used by both PSDBFile.cpp and FSqlSODBFile below.
//--------------------------------------------------------------------------------------------------

// Route SQLite allocation through FMemory without replacing the native Win32 VFS.
static int SqliteMallocInit(void*)
{
	return SQLITE_OK;
}

static void SqliteMallocShutdown(void*)
{
}

static void* SqliteMalloc(int InSizeBytes)
{
	return FMemory::Malloc(InSizeBytes, DEFAULT_ALIGNMENT);
}

static void SqliteFree(void* InPtr)
{
	FMemory::Free(InPtr);
}

static void* SqliteRealloc(void* InPtr, int InSizeBytes)
{
	return FMemory::Realloc(InPtr, InSizeBytes, DEFAULT_ALIGNMENT);
}

static int SqliteMallocSize(void* InPtr)
{
	return (int)FMemory::GetAllocSize(InPtr);
}

static int SqliteMallocRoundup(int InSizeBytes)
{
	return (int)FMemory::QuantizeSize(InSizeBytes, DEFAULT_ALIGNMENT);
}

static constexpr int SqliteWorkaroundHeaderSize = 16;

static void* SqliteWorkaroundMalloc(int InSizeBytes)
{
	void* Result = FMemory::Malloc(InSizeBytes + SqliteWorkaroundHeaderSize, DEFAULT_ALIGNMENT);
	if (Result)
	{
		*(int*)Result = InSizeBytes;
		Result = (char*)Result + SqliteWorkaroundHeaderSize;
	}
	return Result;
}

static void SqliteWorkaroundFree(void* InPtr)
{
	if (InPtr)
	{
		FMemory::Free((char*)InPtr - SqliteWorkaroundHeaderSize);
	}
}

static void* SqliteWorkaroundRealloc(void* InPtr, int InSizeBytes)
{
	if (InPtr)
	{
		InPtr = (char*)InPtr - SqliteWorkaroundHeaderSize;
	}
	void* Result = FMemory::Realloc(InPtr, InSizeBytes + SqliteWorkaroundHeaderSize, DEFAULT_ALIGNMENT);
	if (Result)
	{
		*(int*)Result = InSizeBytes;
		Result = (char*)Result + SqliteWorkaroundHeaderSize;
	}
	return Result;
}

static int SqliteWorkaroundSize(void* InPtr)
{
	return InPtr ? *(int*)((char*)InPtr - SqliteWorkaroundHeaderSize) : 0;
}

static int SqliteWorkaroundRoundup(int InSizeBytes)
{
	return (int)FMemory::QuantizeSize(InSizeBytes + SqliteWorkaroundHeaderSize, DEFAULT_ALIGNMENT) - SqliteWorkaroundHeaderSize;
}

static void RegisterSqliteFMemoryMalloc()
{
	static const sqlite3_mem_methods MallocFuncs = {
		&SqliteMalloc,
		&SqliteFree,
		&SqliteRealloc,
		&SqliteMallocSize,
		&SqliteMallocRoundup,
		&SqliteMallocInit,
		&SqliteMallocShutdown,
		nullptr,
	};
	static const sqlite3_mem_methods WorkaroundMallocFuncs = {
		&SqliteWorkaroundMalloc,
		&SqliteWorkaroundFree,
		&SqliteWorkaroundRealloc,
		&SqliteWorkaroundSize,
		&SqliteWorkaroundRoundup,
		&SqliteMallocInit,
		&SqliteMallocShutdown,
		nullptr,
	};

	void* TempMem = FMemory::Malloc(16);
	const bool bSupportsGetAllocSize = FMemory::GetAllocSize(TempMem) >= 16;
	FMemory::Free(TempMem);

	const int32 MallocRc = sqlite3_config(SQLITE_CONFIG_MALLOC, bSupportsGetAllocSize ? &MallocFuncs : &WorkaroundMallocFuncs);
	if (MallocRc == SQLITE_MISUSE)
	{
		UE_LOGF(LogASDTool, Warning, "SQLite is already initialized; FMemory allocator optimization was not applied (rc=%d)", MallocRc);
	}
	else if (MallocRc != SQLITE_OK)
	{
		UE_LOGF(LogASDTool, Warning, "sqlite3_config(MALLOC, FMemory) failed; allocator optimization was not applied (rc=%d)", MallocRc);
	}
}

static FCriticalSection GSqliteInitCriticalSection;

bool TryInitializeSqlite()
{
	FScopeLock Lock(&GSqliteInitCriticalSection);
	static bool bInitAttempted = false;
	static int32 InitResult = SQLITE_ERROR;
	if (!bInitAttempted)
	{
		// Memory statistics add a global allocation mutex. Disable them before initialization
		// to avoid serializing allocations across independent databases.
		const int32 ConfigRc = sqlite3_config(SQLITE_CONFIG_MEMSTATUS, 0);
		if (ConfigRc == SQLITE_MISUSE)
		{
			UE_LOGF(LogASDTool, Warning, "SQLite is already initialized; memory-statistics optimization was not applied (rc=%d)", ConfigRc);
		}
		else if (ConfigRc != SQLITE_OK)
		{
			UE_LOGF(LogASDTool, Warning, "sqlite3_config(MEMSTATUS, 0) failed; memory-statistics optimization was not applied (rc=%d)", ConfigRc);
		}
		RegisterSqliteFMemoryMalloc();
		InitResult = sqlite3_initialize();
		// Cache failures too: callers must not retry process-wide initialization.
		bInitAttempted = true;
		if (InitResult != SQLITE_OK)
		{
			UE_LOGF(LogASDTool, Error, "sqlite3_initialize failed (rc=%d)", InitResult);
		}
	}
	return InitResult == SQLITE_OK;
}

bool SqlExec(sqlite3* DB, const char* SQL)
{
	char* ErrMsg = nullptr;
	const int32 Rc = sqlite3_exec(DB, SQL, nullptr, nullptr, &ErrMsg);
	if (Rc != SQLITE_OK)
	{
		UE_LOGF(LogASDTool, Error, "SQL error (rc=%d): %s | SQL: %s",
			Rc, ErrMsg ? ErrMsg : "(null)", SQL);
		sqlite3_free(ErrMsg);
		return false;
	}
	return true;
}

bool SqlPrepare(sqlite3* DB, const char* SQL, sqlite3_stmt** OutStmt)
{
	if (sqlite3_prepare_v2(DB, SQL, -1, OutStmt, nullptr) != SQLITE_OK)
	{
		UE_LOGF(LogASDTool, Error, "SQL prepare failed: %s | SQL: %s",
			sqlite3_errmsg(DB), SQL);
		if (OutStmt)
		{
			*OutStmt = nullptr;
		}
		return false;
	}
	return true;
}

//--------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------

static void HashToKey(const uint8* Data, int64 Size, uint8 OutKey[16])
{
	FMD5 MD5;
	MD5.Update(Data, Size);
	MD5.Final(OutKey);
}

/** Hash a plain POD struct to a 16-byte key. */
template<typename T>
static void HashStructToKey(const T& Value, uint8 OutKey[16])
{
	HashToKey(reinterpret_cast<const uint8*>(&Value), sizeof(T), OutKey);
}

/** Execute an INSERT; OR IGNORE duplicates return SQLITE_DONE. */
static bool ExecInsert(sqlite3_stmt* Stmt, const char* ContextName)
{
	const int32 Result = sqlite3_step(Stmt);
	sqlite3_reset(Stmt);
	// Release SQLITE_STATIC bindings before their stack-backed storage leaves scope.
	sqlite3_clear_bindings(Stmt);
	if (Result != SQLITE_DONE)
	{
		UE_LOGF(LogASDTool, Error, "SQLite INSERT failed (%d) for %s", Result, ContextName);
		return false;
	}
	return true;
}

/** Insert non-empty shader bytecode and return its key; empty optional stages need no row. */
static bool InsertShaderBytecode(sqlite3_stmt* Stmt, const TArray<uint8>& DXBCData, const char* TypeStr, uint8 OutKey[16])
{
	if (DXBCData.IsEmpty())
	{
		return true;
	}
	HashToKey(DXBCData.GetData(), DXBCData.Num(), OutKey);
	sqlite3_bind_blob(Stmt, 1, OutKey, 16, SQLITE_STATIC);
	sqlite3_bind_text(Stmt, 2, TypeStr, -1, SQLITE_STATIC);
	sqlite3_bind_blob(Stmt, 3, DXBCData.GetData(), (int)DXBCData.Num(), SQLITE_STATIC);
	return ExecInsert(Stmt, TypeStr);
}

//--------------------------------------------------------------------------------------------------
// InsertGraphicsState
// Inserts all graphics PSO state into the normalized sub-tables.
// Returns 16-byte MD5 keys for each FK that pipeline_states needs.
//--------------------------------------------------------------------------------------------------

bool FSqlSODBFile::InsertGraphicsState(
	const FD3D12GraphicsPSOState& State,
	const TArray<D3D12_INPUT_ELEMENT_DESC>& InputElements, FGraphicsStateKeys& OutKeys)
{
	// ---- depth_stencil_op_descs (FrontFace + BackFace) ----
	// Row layout: (Key, StencilFailOp, StencilDepthFailOp, StencilPassOp, StencilFunc, StencilReadMask, StencilWriteMask)
	// Key = MD5 of the 6 integer fields packed as a struct
	struct FStencilOpRow
	{
		int32 StencilFailOp;
		int32 StencilDepthFailOp;
		int32 StencilPassOp;
		int32 StencilFunc;
		int32 StencilReadMask;
		int32 StencilWriteMask;
	};

	auto InsertStencilOp = [this, &State](const D3D12_DEPTH_STENCILOP_DESC& Op, uint8 OutKey[16])
	{
		FStencilOpRow Row;
		Row.StencilFailOp      = (int32)Op.StencilFailOp;
		Row.StencilDepthFailOp = (int32)Op.StencilDepthFailOp;
		Row.StencilPassOp      = (int32)Op.StencilPassOp;
		Row.StencilFunc        = (int32)Op.StencilFunc;
		Row.StencilReadMask    = (int32)State.DepthStencilDesc.StencilReadMask;
		Row.StencilWriteMask   = (int32)State.DepthStencilDesc.StencilWriteMask;
		HashStructToKey(Row, OutKey);

		sqlite3_bind_blob(StmtDepthStencilOp, 1, OutKey, 16, SQLITE_STATIC);
		sqlite3_bind_int(StmtDepthStencilOp,  2, Row.StencilFailOp);
		sqlite3_bind_int(StmtDepthStencilOp,  3, Row.StencilDepthFailOp);
		sqlite3_bind_int(StmtDepthStencilOp,  4, Row.StencilPassOp);
		sqlite3_bind_int(StmtDepthStencilOp,  5, Row.StencilFunc);
		sqlite3_bind_int(StmtDepthStencilOp,  6, Row.StencilReadMask);
		sqlite3_bind_int(StmtDepthStencilOp,  7, Row.StencilWriteMask);
		if (!ExecInsert(StmtDepthStencilOp, "depth_stencil_op_descs"))
		{
			return false;
		}
		return true;
	};

	uint8 FrontFaceKey[16] = {};
	uint8 BackFaceKey[16]  = {};
	if (!InsertStencilOp(State.DepthStencilDesc.FrontFace, FrontFaceKey) ||
		!InsertStencilOp(State.DepthStencilDesc.BackFace, BackFaceKey))
	{
		return false;
	}

	// ---- depth_stencil_descs ----
	// Key = MD5 of {DepthEnable, DepthWriteMask, DepthFunc, StencilEnable, FrontFaceKey, BackFaceKey, DepthBoundsTestEnable}
	{
		struct FDSRow
		{
			int32 DepthEnable;
			int32 DepthWriteMask;
			int32 DepthFunc;
			int32 StencilEnable;
			uint8 FrontFaceKey[16];
			uint8 BackFaceKey[16];
			int32 DepthBoundsTestEnable;
		};
		FDSRow Row;
		Row.DepthEnable            = State.DepthStencilDesc.DepthEnable        ? 1 : 0;
		Row.DepthWriteMask         = (int32)State.DepthStencilDesc.DepthWriteMask;
		Row.DepthFunc              = (int32)State.DepthStencilDesc.DepthFunc;
		Row.StencilEnable          = State.DepthStencilDesc.StencilEnable       ? 1 : 0;
		FMemory::Memcpy(Row.FrontFaceKey, FrontFaceKey, 16);
		FMemory::Memcpy(Row.BackFaceKey,  BackFaceKey,  16);
		Row.DepthBoundsTestEnable  = State.DepthStencilDesc.DepthBoundsTestEnable ? 1 : 0;
		HashStructToKey(Row, OutKeys.DepthStencilKey);

		sqlite3_bind_blob(StmtDepthStencil, 1, OutKeys.DepthStencilKey, 16, SQLITE_STATIC);
		sqlite3_bind_int(StmtDepthStencil,  2, Row.DepthEnable);
		sqlite3_bind_int(StmtDepthStencil,  3, Row.DepthWriteMask);
		sqlite3_bind_int(StmtDepthStencil,  4, Row.DepthFunc);
		sqlite3_bind_int(StmtDepthStencil,  5, Row.StencilEnable);
		sqlite3_bind_blob(StmtDepthStencil, 6, FrontFaceKey, 16, SQLITE_STATIC);
		sqlite3_bind_blob(StmtDepthStencil, 7, BackFaceKey,  16, SQLITE_STATIC);
		sqlite3_bind_int(StmtDepthStencil,  8, Row.DepthBoundsTestEnable);
		if (!ExecInsert(StmtDepthStencil, "depth_stencil_descs"))
		{
			return false;
		}
	}

	// ---- render_target_formats ----
	// Key = MD5 of {RTFormat0..7, NumRenderTargets}
	{
		struct FRTFRow
		{
			int32 RTFormat[8];
			int32 NumRenderTargets;
		};
		FRTFRow Row;
		FMemory::Memzero(Row);
		Row.NumRenderTargets = (int32)State.RTFormats.NumRenderTargets;
		for (uint32 i = 0; i < 8; ++i)
		{
			Row.RTFormat[i] = (int32)State.RTFormats.RTFormats[i];
		}
		HashStructToKey(Row, OutKeys.RTFormatsKey);

		sqlite3_bind_blob(StmtRTFormats, 1, OutKeys.RTFormatsKey, 16, SQLITE_STATIC);
		for (int32 i = 0; i < 8; ++i)
		{
			sqlite3_bind_int(StmtRTFormats, 2 + i, Row.RTFormat[i]);
		}
		sqlite3_bind_int(StmtRTFormats, 10, Row.NumRenderTargets);
		if (!ExecInsert(StmtRTFormats, "render_target_formats"))
		{
			return false;
		}
	}

	// ---- render_target_blend_descs (one row per RT slot) ----
	// Key = MD5 of the 10 integer fields
	uint8 RTBlendKeys[8][16] = {};
	{
		struct FRTBlendRow
		{
			int32 BlendEnable;
			int32 LogicOpEnable;
			int32 SrcBlend;
			int32 DestBlend;
			int32 BlendOp;
			int32 SrcBlendAlpha;
			int32 DestBlendAlpha;
			int32 BlendOpAlpha;
			int32 LogicOp;
			int32 RenderTargetWriteMask;
		};

		for (int32 RTIdx = 0; RTIdx < 8; ++RTIdx)
		{
			const D3D12_RENDER_TARGET_BLEND_DESC& RT = State.BlendDesc.RenderTarget[RTIdx];
			FRTBlendRow Row;
			Row.BlendEnable           = RT.BlendEnable          ? 1 : 0;
			Row.LogicOpEnable         = RT.LogicOpEnable         ? 1 : 0;
			Row.SrcBlend              = (int32)RT.SrcBlend;
			Row.DestBlend             = (int32)RT.DestBlend;
			Row.BlendOp               = (int32)RT.BlendOp;
			Row.SrcBlendAlpha         = (int32)RT.SrcBlendAlpha;
			Row.DestBlendAlpha        = (int32)RT.DestBlendAlpha;
			Row.BlendOpAlpha          = (int32)RT.BlendOpAlpha;
			Row.LogicOp               = (int32)RT.LogicOp;
			Row.RenderTargetWriteMask = (int32)RT.RenderTargetWriteMask;
			HashStructToKey(Row, RTBlendKeys[RTIdx]);

			sqlite3_bind_blob(StmtRTBlend, 1,  RTBlendKeys[RTIdx], 16, SQLITE_STATIC);
			sqlite3_bind_int(StmtRTBlend,  2,  Row.BlendEnable);
			sqlite3_bind_int(StmtRTBlend,  3,  Row.LogicOpEnable);
			sqlite3_bind_int(StmtRTBlend,  4,  Row.SrcBlend);
			sqlite3_bind_int(StmtRTBlend,  5,  Row.DestBlend);
			sqlite3_bind_int(StmtRTBlend,  6,  Row.BlendOp);
			sqlite3_bind_int(StmtRTBlend,  7,  Row.SrcBlendAlpha);
			sqlite3_bind_int(StmtRTBlend,  8,  Row.DestBlendAlpha);
			sqlite3_bind_int(StmtRTBlend,  9,  Row.BlendOpAlpha);
			sqlite3_bind_int(StmtRTBlend,  10, Row.LogicOp);
			sqlite3_bind_int(StmtRTBlend,  11, Row.RenderTargetWriteMask);
			if (!ExecInsert(StmtRTBlend, "render_target_blend_descs"))
			{
				return false;
			}
		}
	}

	// ---- blend_descs ----
	// Key = MD5 of {AlphaToCoverageEnable, IndependentBlendEnable, RTBlendKey0..7}
	{
		struct FBlendRow
		{
			int32 AlphaToCoverageEnable;
			int32 IndependentBlendEnable;
			uint8 RTBlendKey[8][16];
		};
		FBlendRow Row;
		Row.AlphaToCoverageEnable  = State.BlendDesc.AlphaToCoverageEnable  ? 1 : 0;
		Row.IndependentBlendEnable = State.BlendDesc.IndependentBlendEnable ? 1 : 0;
		FMemory::Memcpy(Row.RTBlendKey, RTBlendKeys, sizeof(RTBlendKeys));
		HashStructToKey(Row, OutKeys.BlendKey);

		sqlite3_bind_blob(StmtBlend, 1,  OutKeys.BlendKey, 16, SQLITE_STATIC);
		sqlite3_bind_int(StmtBlend,  2,  Row.AlphaToCoverageEnable);
		sqlite3_bind_int(StmtBlend,  3,  Row.IndependentBlendEnable);
		for (int32 i = 0; i < 8; ++i)
		{
			sqlite3_bind_blob(StmtBlend, 4 + i, RTBlendKeys[i], 16, SQLITE_STATIC);
		}
		if (!ExecInsert(StmtBlend, "blend_descs"))
		{
			return false;
		}
	}

	// ---- rasterizer_descs ----
	// DepthBias stored as REAL -- convert back from integer: float = DepthBias / (1<<24)
	// Key = MD5 of the packed float/int fields
	{
		struct FRastRow
		{
			int32 FillMode;
			int32 CullMode;
			int32 FrontCounterClockwise;
			float DepthBias;             // REAL column
			float DepthBiasClamp;        // REAL column
			float SlopeScaledDepthBias;  // REAL column
			int32 DepthClipEnable;
			int32 LineRasterizationMode; // hardcoded 0
			int32 ForcedSampleCount;     // hardcoded 0
			int32 ConservativeRaster;    // hardcoded 0
		};
		FRastRow Row;
		Row.FillMode              = (int32)State.RasterizerDesc.FillMode;
		Row.CullMode              = (int32)State.RasterizerDesc.CullMode;
		Row.FrontCounterClockwise = State.RasterizerDesc.FrontCounterClockwise ? 1 : 0;
		Row.DepthBias             = (float)State.RasterizerDesc.DepthBias / (float)(1 << 24);
		Row.DepthBiasClamp        = State.RasterizerDesc.DepthBiasClamp;
		Row.SlopeScaledDepthBias  = State.RasterizerDesc.SlopeScaledDepthBias;
		Row.DepthClipEnable       = State.RasterizerDesc.DepthClipEnable ? 1 : 0;
		Row.LineRasterizationMode = 0;
		Row.ForcedSampleCount     = 0;
		Row.ConservativeRaster    = 0;
		HashStructToKey(Row, OutKeys.RasterizerKey);

		sqlite3_bind_blob(StmtRasterizer, 1,  OutKeys.RasterizerKey, 16, SQLITE_STATIC);
		sqlite3_bind_int(StmtRasterizer,  2,  Row.FillMode);
		sqlite3_bind_int(StmtRasterizer,  3,  Row.CullMode);
		sqlite3_bind_int(StmtRasterizer,  4,  Row.FrontCounterClockwise);
		sqlite3_bind_double(StmtRasterizer, 5, (double)Row.DepthBias);
		sqlite3_bind_double(StmtRasterizer, 6, (double)Row.DepthBiasClamp);
		sqlite3_bind_double(StmtRasterizer, 7, (double)Row.SlopeScaledDepthBias);
		sqlite3_bind_int(StmtRasterizer,  8,  Row.DepthClipEnable);
		sqlite3_bind_int(StmtRasterizer,  9,  Row.LineRasterizationMode);
		sqlite3_bind_int(StmtRasterizer,  10, Row.ForcedSampleCount);
		sqlite3_bind_int(StmtRasterizer,  11, Row.ConservativeRaster);
		if (!ExecInsert(StmtRasterizer, "rasterizer_descs"))
		{
			return false;
		}
	}

	// ---- input_element_descs + input_layout_to_input_element_associations ----
	// Only for VS pipelines (InputElements non-empty)
	if (!InputElements.IsEmpty())
	{
		// Hash each input element row, then hash the concatenated key array to get the layout key
		TArray<uint8> ElementKeys;
		ElementKeys.Reserve(InputElements.Num() * 16);

		for (const D3D12_INPUT_ELEMENT_DESC& Elem : InputElements)
		{
			// Row: SemanticName, SemanticIndex, Format, InputSlot, AlignedByteOffset, InputSlotClass, InstanceDataStepRate
			// Key = MD5 of integer fields (SemanticName is always "ATTRIBUTE" -- not hashed, consistent)
			struct FElemRow
			{
				int32 SemanticIndex;
				int32 Format;
				int32 InputSlot;
				int32 AlignedByteOffset;
				int32 InputSlotClass;
				int32 InstanceDataStepRate;
			};
			FElemRow Row;
			Row.SemanticIndex        = (int32)Elem.SemanticIndex;
			Row.Format               = (int32)Elem.Format;
			Row.InputSlot            = (int32)Elem.InputSlot;
			Row.AlignedByteOffset    = (int32)Elem.AlignedByteOffset;
			Row.InputSlotClass       = (int32)Elem.InputSlotClass;
			Row.InstanceDataStepRate = (int32)Elem.InstanceDataStepRate;

			uint8 ElemKey[16] = {};
			HashStructToKey(Row, ElemKey);

			// Insert element row
			sqlite3_bind_blob(StmtInputElement, 1, ElemKey, 16, SQLITE_STATIC);
			checkf(Elem.SemanticName != nullptr && FCStringAnsi::Strcmp(Elem.SemanticName, kAssumedInputSemanticName) == 0,
				TEXT("ASDTool only supports input elements with SemanticName=\"%hs\"; got \"%hs\""),
				kAssumedInputSemanticName, Elem.SemanticName ? Elem.SemanticName : "(null)");
			sqlite3_bind_text(StmtInputElement, 2, kAssumedInputSemanticName, -1, SQLITE_STATIC);
			sqlite3_bind_int(StmtInputElement,  3, Row.SemanticIndex);
			sqlite3_bind_int(StmtInputElement,  4, Row.Format);
			sqlite3_bind_int(StmtInputElement,  5, Row.InputSlot);
			sqlite3_bind_int(StmtInputElement,  6, Row.AlignedByteOffset);
			sqlite3_bind_int(StmtInputElement,  7, Row.InputSlotClass);
			sqlite3_bind_int(StmtInputElement,  8, Row.InstanceDataStepRate);
			if (!ExecInsert(StmtInputElement, "input_element_descs"))
			{
				return false;
			}

			ElementKeys.Append(ElemKey, 16);
		}

		// InputLayoutKey = MD5 of concatenated element keys
		HashToKey(ElementKeys.GetData(), ElementKeys.Num(), OutKeys.InputLayoutKey);
		OutKeys.bHasInputLayout = true;

		// Insert one association row per element
		for (int32 ElemIdx = 0; ElemIdx < InputElements.Num(); ++ElemIdx)
		{
			const uint8* ElemKey = ElementKeys.GetData() + ElemIdx * 16;
			sqlite3_bind_blob(StmtInputLayoutAssoc, 1, OutKeys.InputLayoutKey, 16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtInputLayoutAssoc, 2, ElemKey, 16, SQLITE_STATIC);
			if (!ExecInsert(StmtInputLayoutAssoc, "input_layout_to_input_element_associations"))
			{
				return false;
			}
		}
	}

	return true;
}

//--------------------------------------------------------------------------------------------------
// FSqlSODBFile -- method implementations
//--------------------------------------------------------------------------------------------------

FSqlSODBFile::~FSqlSODBFile()
{
	Close();
}

bool FSqlSODBFile::PrepareWriteStatements()
{
	SqlPrepare(DB, "INSERT OR IGNORE INTO root_signatures (Key, value) VALUES (?, ?)", &StmtRootSig);
	SqlPrepare(DB, "INSERT OR IGNORE INTO shader_bytecode (Key, Type, Bytecode) VALUES (?, ?, ?)", &StmtBytecode);
	SqlPrepare(DB, "INSERT INTO pipeline_states (Key, RootSignature, ByteCode_CS) VALUES (?, ?, ?)", &StmtPSO);
	SqlPrepare(DB, "INSERT INTO groups (Key, PSOKey, Version) VALUES (?, ?, ?)", &StmtGroup);

	SqlPrepare(DB,
		"INSERT INTO pipeline_states (Key, RootSignature, "
		"ByteCode_VS, ByteCode_PS, ByteCode_GS, ByteCode_MS, ByteCode_AS, "
		"DepthStencilDesc, RenderTargetFormats, BlendDesc, RasterizerDesc, InputLayout, "
		"SampleDesc_Count, SampleDesc_Quality, SampleMask, PrimitiveTopology, DSVFormat, "
		"NodeMask, IBStripCutValue) "
		"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
		&StmtPSO_Graphics);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO depth_stencil_op_descs "
		"(Key, StencilFailOp, StencilDepthFailOp, StencilPassOp, StencilFunc, StencilReadMask, StencilWriteMask) "
		"VALUES (?, ?, ?, ?, ?, ?, ?)",
		&StmtDepthStencilOp);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO depth_stencil_descs "
		"(Key, DepthEnable, DepthWriteMask, DepthFunc, StencilEnable, FrontFace, BackFace, DepthBoundsTestEnable) "
		"VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
		&StmtDepthStencil);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO render_target_blend_descs "
		"(Key, BlendEnable, LogicOpEnable, SrcBlend, DestBlend, BlendOp, SrcBlendAlpha, DestBlendAlpha, BlendOpAlpha, LogicOp, RenderTargetWriteMask) "
		"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
		&StmtRTBlend);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO blend_descs "
		"(Key, AlphaToCoverageEnable, IndependentBlendEnable, "
		"RenderTarget0, RenderTarget1, RenderTarget2, RenderTarget3, "
		"RenderTarget4, RenderTarget5, RenderTarget6, RenderTarget7) "
		"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
		&StmtBlend);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO rasterizer_descs "
		"(Key, FillMode, CullMode, FrontCounterClockwise, DepthBias, DepthBiasClamp, SlopeScaledDepthBias, "
		"DepthClipEnable, LineRasterizationMode, ForcedSampleCount, ConservativeRaster) "
		"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
		&StmtRasterizer);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO render_target_formats "
		"(Key, RTFormat0, RTFormat1, RTFormat2, RTFormat3, RTFormat4, RTFormat5, RTFormat6, RTFormat7, NumRenderTargets) "
		"VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
		&StmtRTFormats);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO input_element_descs "
		"(Key, SemanticName, SemanticIndex, Format, InputSlot, AlignedByteOffset, InputSlotClass, InstanceDataStepRate) "
		"VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
		&StmtInputElement);
	SqlPrepare(DB,
		"INSERT OR IGNORE INTO input_layout_to_input_element_associations (InputLayoutKey, InputElementKey) VALUES (?, ?)",
		&StmtInputLayoutAssoc);

	const bool bAllStmtsOK =
		StmtRootSig && StmtBytecode && StmtPSO && StmtGroup &&
		StmtPSO_Graphics && StmtDepthStencilOp && StmtDepthStencil &&
		StmtRTBlend && StmtBlend && StmtRasterizer && StmtRTFormats &&
		StmtInputElement && StmtInputLayoutAssoc;
	if (!bAllStmtsOK)
	{
		UE_LOGF(LogASDTool, Error, "Failed to prepare one or more SQLite statements");
		return false;
	}
	return true;
}

bool FSqlSODBFile::BeginWrite(const FString& Path, bool bCreateSchema)
{
	bWriteFailed = false;
	bWriteFinalized = false;
	const int32 Result = sqlite3_open(TCHAR_TO_UTF8(*Path), &DB);
	if (Result != SQLITE_OK || !DB)
	{
		UE_LOGF(LogASDTool, Error, "Failed to open SQLite database '%ls': %s", *Path, sqlite3_errmsg(DB));
		Close();
		return false;
	}

	// OFF cannot roll back failed writes. MEMORY keeps rollback data without journal disk I/O.
	if (!SqlExec(DB, "PRAGMA synchronous = OFF") ||
		!SqlExec(DB, "PRAGMA journal_mode = MEMORY"))
	{
		Close();
		return false;
	}

	// SQLite can leave the journal mode unchanged without an error.
	bool bMemoryJournal = false;
	{
		sqlite3_stmt* JournalStmt = nullptr;
		ON_SCOPE_EXIT
		{
			sqlite3_finalize(JournalStmt);
		};
		if (SqlPrepare(DB, "PRAGMA journal_mode", &JournalStmt) && sqlite3_step(JournalStmt) == SQLITE_ROW)
		{
			const char* JournalMode = reinterpret_cast<const char*>(sqlite3_column_text(JournalStmt, 0));
			bMemoryJournal = JournalMode && FCStringAnsi::Stricmp(JournalMode, "memory") == 0;
			bMemoryJournal &= sqlite3_step(JournalStmt) == SQLITE_DONE;
		}
	}
	if (!bMemoryJournal || !SqlExec(DB, "BEGIN TRANSACTION"))
	{
		UE_LOGF(LogASDTool, Error, "Failed to start rollback-capable SODB transaction");
		Close();
		return false;
	}

	// Version and application id are stamped only when creating the schema; WriteExisting inserts into
	// a template that already carries them, so relabeling it could misdescribe its tables.
	if ((bCreateSchema &&
			(!SqlExec(DB, ASD_SQL_SODB_SCHEMA_V3 ? "PRAGMA user_version = 3" : "PRAGMA user_version = 2") ||
			 !SqlExec(DB, "PRAGMA application_id = 222122203") || // 0xD3D50DB
			 !CreateSchema())) ||
		!PrepareWriteStatements())
	{
		bWriteFailed = true;
		Close();
		return false;
	}
	return true;
}

bool FSqlSODBFile::CreateSchema()
{
	// Schema DDL must match D3D12StateObjectDatabase EXACTLY (including whitespace)
	// because D3D12StateObjectCompiler parses sqlite_master DDL literally.
	// Reference: https://microsoft.github.io/DirectX-Specs/d3d/StateObjectDatabase.html (SQL Database Schema section)
	bool bSucceeded = true;
	bSucceeded &= SqlExec(DB, "CREATE TABLE root_signatures (Key BLOB NOT NULL PRIMARY KEY , value BLOB NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE input_element_descs (Key BLOB NOT NULL PRIMARY KEY , SemanticName TEXT NOT NULL ,SemanticIndex INTEGER NOT NULL ,Format INTEGER NOT NULL ,InputSlot INTEGER NOT NULL ,AlignedByteOffset INTEGER NOT NULL ,InputSlotClass INTEGER NOT NULL ,InstanceDataStepRate INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE state_objects (Key BLOB NOT NULL PRIMARY KEY , Type INTEGER  ,NodeMask INTEGER  ,Flags INTEGER  ,AddToStateObjectParent BLOB  ,FOREIGN KEY(AddToStateObjectParent) REFERENCES state_objects(Key))");
#if ASD_SQL_SODB_SCHEMA_V3
	bSucceeded &= SqlExec(DB, "CREATE TABLE features (Key INTEGER NOT NULL PRIMARY KEY , feature_id TEXT NOT NULL ,version INTEGER NOT NULL ,policy INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE pipeline_state_features (PipelineStateKey BLOB NOT NULL ,FeatureKey INTEGER NOT NULL ,FOREIGN KEY(PipelineStateKey) REFERENCES pipeline_states(Key),FOREIGN KEY(FeatureKey) REFERENCES features(Key),UNIQUE(PipelineStateKey, FeatureKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE state_object_features (StateObjectKey BLOB NOT NULL ,FeatureKey INTEGER NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(FeatureKey) REFERENCES features(Key),UNIQUE(StateObjectKey, FeatureKey))");
#endif
	bSucceeded &= SqlExec(DB, "CREATE TABLE shader_bytecode (Key BLOB NOT NULL PRIMARY KEY , Type TEXT  ,Bytecode BLOB  )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE exports (Key BLOB NOT NULL PRIMARY KEY , Name TEXT NOT NULL ,ExportToRename TEXT  ,Flags INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE depth_stencil_op_descs (Key BLOB NOT NULL PRIMARY KEY , StencilFailOp INTEGER NOT NULL ,StencilDepthFailOp INTEGER NOT NULL ,StencilPassOp INTEGER NOT NULL ,StencilFunc INTEGER NOT NULL ,StencilReadMask INTEGER NOT NULL ,StencilWriteMask INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE depth_stencil_descs (Key BLOB NOT NULL PRIMARY KEY , DepthEnable INTEGER NOT NULL ,DepthWriteMask INTEGER NOT NULL ,DepthFunc INTEGER NOT NULL ,StencilEnable INTEGER NOT NULL ,FrontFace BLOB NOT NULL ,BackFace BLOB NOT NULL ,DepthBoundsTestEnable INTEGER NOT NULL ,FOREIGN KEY(FrontFace) REFERENCES depth_stencil_op_descs(Key),FOREIGN KEY(BackFace) REFERENCES depth_stencil_op_descs(Key))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE render_target_formats (Key BLOB NOT NULL PRIMARY KEY , RTFormat0 INTEGER NOT NULL ,RTFormat1 INTEGER NOT NULL ,RTFormat2 INTEGER NOT NULL ,RTFormat3 INTEGER NOT NULL ,RTFormat4 INTEGER NOT NULL ,RTFormat5 INTEGER NOT NULL ,RTFormat6 INTEGER NOT NULL ,RTFormat7 INTEGER NOT NULL ,NumRenderTargets INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE render_target_blend_descs (Key BLOB NOT NULL PRIMARY KEY , BlendEnable INTEGER NOT NULL ,LogicOpEnable INTEGER NOT NULL ,SrcBlend INTEGER NOT NULL ,DestBlend INTEGER NOT NULL ,BlendOp INTEGER NOT NULL ,SrcBlendAlpha INTEGER NOT NULL ,DestBlendAlpha INTEGER NOT NULL ,BlendOpAlpha INTEGER NOT NULL ,LogicOp INTEGER NOT NULL ,RenderTargetWriteMask INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE blend_descs (Key BLOB NOT NULL PRIMARY KEY , AlphaToCoverageEnable INTEGER NOT NULL ,IndependentBlendEnable INTEGER NOT NULL ,RenderTarget0 BLOB  ,RenderTarget1 BLOB  ,RenderTarget2 BLOB  ,RenderTarget3 BLOB  ,RenderTarget4 BLOB  ,RenderTarget5 BLOB  ,RenderTarget6 BLOB  ,RenderTarget7 BLOB  ,FOREIGN KEY(RenderTarget0) REFERENCES render_target_blend_descs(Key),FOREIGN KEY(RenderTarget1) REFERENCES render_target_blend_descs(Key),FOREIGN KEY(RenderTarget2) REFERENCES render_target_blend_descs(Key),FOREIGN KEY(RenderTarget3) REFERENCES render_target_blend_descs(Key),FOREIGN KEY(RenderTarget4) REFERENCES render_target_blend_descs(Key),FOREIGN KEY(RenderTarget5) REFERENCES render_target_blend_descs(Key),FOREIGN KEY(RenderTarget6) REFERENCES render_target_blend_descs(Key),FOREIGN KEY(RenderTarget7) REFERENCES render_target_blend_descs(Key))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE rasterizer_descs (Key BLOB NOT NULL PRIMARY KEY , FillMode INTEGER NOT NULL ,CullMode INTEGER NOT NULL ,FrontCounterClockwise INTEGER NOT NULL ,DepthBias REAL NOT NULL ,DepthBiasClamp REAL NOT NULL ,SlopeScaledDepthBias REAL NOT NULL ,DepthClipEnable INTEGER NOT NULL ,LineRasterizationMode INTEGER NOT NULL ,ForcedSampleCount INTEGER NOT NULL ,ConservativeRaster INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE view_instancing_descs (Key BLOB NOT NULL PRIMARY KEY , ViewInstanceCount INTEGER NOT NULL ,RenderFlags INTEGER NOT NULL ,ViewportArrayIndex0 INTEGER  ,RenderTargetArrayIndex0 INTEGER  ,ViewportArrayIndex1 INTEGER  ,RenderTargetArrayIndex1 INTEGER  ,ViewportArrayIndex2 INTEGER  ,RenderTargetArrayIndex2 INTEGER  ,ViewportArrayIndex3 INTEGER  ,RenderTargetArrayIndex3 INTEGER  )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_declarations (Key BLOB NOT NULL PRIMARY KEY , Stream INTEGER NOT NULL ,SemanticName TEXT NOT NULL ,SemanticIndex INTEGER NOT NULL ,StartComponent INTEGER NOT NULL ,ComponentCount INTEGER NOT NULL ,OutputSlot INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE stream_out_descs (Key BLOB NOT NULL PRIMARY KEY , BufferStride0 INTEGER NOT NULL ,BufferStride1 INTEGER NOT NULL ,BufferStride2 INTEGER NOT NULL ,BufferStride3 INTEGER NOT NULL ,NumStrides INTEGER NOT NULL ,RasterizedStream INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE rt_hit_groups (Key BLOB NOT NULL PRIMARY KEY , HitGroupExport TEXT NOT NULL ,Type INTEGER NOT NULL ,AnyHitShaderImport TEXT  ,ClosestHitShaderImport TEXT  ,IntersectionShaderImport TEXT  )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE rt_shader_config (Key BLOB NOT NULL PRIMARY KEY , MaxPayloadSizeInBytes INTEGER NOT NULL ,MaxAttributeSizeInBytes INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE rt_pipeline_config (Key BLOB NOT NULL PRIMARY KEY , MaxTraceRecursionDepth INTEGER NOT NULL ,Flags INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE dxil_subobject_to_exports_associations (Key BLOB NOT NULL PRIMARY KEY , SubobjectToAssociate TEXT NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE subobject_to_exports_associations (Key BLOB NOT NULL PRIMARY KEY , SubobjectType INTEGER NOT NULL ,SubobjectKey BLOB NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE generic_programs (Key BLOB NOT NULL PRIMARY KEY , ProgramName TEXT  ,InputLayout BLOB  ,DepthStencilDesc BLOB  ,RenderTargetFormats BLOB  ,BlendDesc BLOB  ,RasterizerDesc BLOB  ,ViewInstancingDesc BLOB  ,StreamOutDesc BLOB  ,SampleDesc_Count INTEGER  ,SampleDesc_Quality INTEGER  ,SampleMask INTEGER  ,IBStripCutValue INTEGER  ,PrimitiveTopology INTEGER  ,DSVFormat INTEGER  ,NodeMask INTEGER  ,Flags INTEGER  ,FOREIGN KEY(DepthStencilDesc) REFERENCES depth_stencil_descs(Key),FOREIGN KEY(RenderTargetFormats) REFERENCES render_target_formats(Key),FOREIGN KEY(BlendDesc) REFERENCES blend_descs(Key),FOREIGN KEY(RasterizerDesc) REFERENCES rasterizer_descs(Key),FOREIGN KEY(ViewInstancingDesc) REFERENCES view_instancing_descs(Key),FOREIGN KEY(StreamOutDesc) REFERENCES stream_out_descs(Key))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE pipeline_states (Key BLOB NOT NULL PRIMARY KEY , RootSignature BLOB  ,InputLayout BLOB  ,ByteCode_VS BLOB  ,ByteCode_PS BLOB  ,ByteCode_HS BLOB  ,ByteCode_DS BLOB  ,ByteCode_GS BLOB  ,ByteCode_AS BLOB  ,ByteCode_MS BLOB  ,ByteCode_CS BLOB  ,DepthStencilDesc BLOB  ,RenderTargetFormats BLOB  ,BlendDesc BLOB  ,RasterizerDesc BLOB  ,ViewInstancingDesc BLOB  ,StreamOutDesc BLOB  ,SampleDesc_Count INTEGER  ,SampleDesc_Quality INTEGER  ,SampleMask INTEGER  ,IBStripCutValue INTEGER  ,PrimitiveTopology INTEGER  ,DSVFormat INTEGER  ,NodeMask INTEGER  ,Flags INTEGER  ,FOREIGN KEY(RootSignature) REFERENCES root_signatures(Key),FOREIGN KEY(ByteCode_VS) REFERENCES shader_bytecode(Key),FOREIGN KEY(ByteCode_PS) REFERENCES shader_bytecode(Key),FOREIGN KEY(ByteCode_HS) REFERENCES shader_bytecode(Key),FOREIGN KEY(ByteCode_DS) REFERENCES shader_bytecode(Key),FOREIGN KEY(ByteCode_GS) REFERENCES shader_bytecode(Key),FOREIGN KEY(ByteCode_AS) REFERENCES shader_bytecode(Key),FOREIGN KEY(ByteCode_MS) REFERENCES shader_bytecode(Key),FOREIGN KEY(ByteCode_CS) REFERENCES shader_bytecode(Key),FOREIGN KEY(DepthStencilDesc) REFERENCES depth_stencil_descs(Key),FOREIGN KEY(RenderTargetFormats) REFERENCES render_target_formats(Key),FOREIGN KEY(BlendDesc) REFERENCES blend_descs(Key),FOREIGN KEY(RasterizerDesc) REFERENCES rasterizer_descs(Key),FOREIGN KEY(ViewInstancingDesc) REFERENCES view_instancing_descs(Key),FOREIGN KEY(StreamOutDesc) REFERENCES stream_out_descs(Key))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE work_graphs (Key BLOB NOT NULL PRIMARY KEY , ProgramName TEXT NOT NULL ,Flags INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE node_ids (Key BLOB NOT NULL PRIMARY KEY , Name TEXT NOT NULL ,ArrayIndex INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE TABLE node_output_overrides (Key BLOB NOT NULL PRIMARY KEY , OutputIndex INTEGER NOT NULL ,NewName BLOB  ,AllowSparseNodes INTEGER  ,MaxRecords INTEGER  ,MaxRecordsSharedWithOutputIndex INTEGER  ,FOREIGN KEY(NewName) REFERENCES node_ids(Key))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE shader_nodes (Key BLOB NOT NULL PRIMARY KEY , ShaderOrProgram TEXT NOT NULL ,NodeType INTEGER NOT NULL ,OverridesType INTEGER NOT NULL ,LocalRootArgumentsTableIndex INTEGER  ,ProgramEntry INTEGER  ,NewName BLOB  ,ShareInputOf BLOB  ,DispatchGridX INTEGER  ,DispatchGridY INTEGER  ,DispatchGridZ INTEGER  ,MaxDispatchGridX INTEGER  ,MaxDispatchGridY INTEGER  ,MaxDispatchGridZ INTEGER  ,MaxInputRecordsPerGraphEntryRecord_RecordCount INTEGER  ,MaxInputRecordsPerGraphEntryRecord_bCountSharedAcrossNodeArray INTEGER  ,FOREIGN KEY(NewName) REFERENCES node_ids(Key),FOREIGN KEY(ShareInputOf) REFERENCES node_ids(Key))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE input_layout_to_input_element_associations (InputLayoutKey BLOB NOT NULL ,InputElementKey BLOB NOT NULL ,FOREIGN KEY(InputElementKey) REFERENCES input_element_descs(Key),UNIQUE(InputLayoutKey, InputElementKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE stream_output_desc_to_stream_output_decl_associations (StreamOutDescKey BLOB NOT NULL ,StreamOutDeclKey BLOB NOT NULL ,FOREIGN KEY(StreamOutDescKey) REFERENCES stream_out_descs(Key),FOREIGN KEY(StreamOutDeclKey) REFERENCES so_declarations(Key),UNIQUE(StreamOutDescKey, StreamOutDeclKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_global_rs_associations (StateObjectKey BLOB NOT NULL ,RootSignatureKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(RootSignatureKey) REFERENCES root_signatures(Key),UNIQUE(StateObjectKey, RootSignatureKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_local_rs_associations (StateObjectKey BLOB NOT NULL ,RootSignatureKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(RootSignatureKey) REFERENCES root_signatures(Key),UNIQUE(StateObjectKey, RootSignatureKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_dxil_lib_associations (StateObjectKey BLOB NOT NULL ,DxilLibKey BLOB NOT NULL ,ExportKey BLOB  ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(DxilLibKey) REFERENCES shader_bytecode(Key),FOREIGN KEY(ExportKey) REFERENCES exports(Key),UNIQUE(StateObjectKey, DxilLibKey, ExportKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_existing_so_associations (StateObjectKey BLOB NOT NULL ,ExistingStateObjectKey BLOB NOT NULL ,ExportKey BLOB  ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(ExistingStateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(ExportKey) REFERENCES exports(Key),UNIQUE(StateObjectKey, ExistingStateObjectKey, ExportKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_hit_group_associations (StateObjectKey BLOB NOT NULL ,HitGroupKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(HitGroupKey) REFERENCES rt_hit_groups(Key),UNIQUE(StateObjectKey, HitGroupKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_rt_shader_config_associations (StateObjectKey BLOB NOT NULL ,ShaderConfigKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(ShaderConfigKey) REFERENCES rt_shader_config(Key),UNIQUE(StateObjectKey, ShaderConfigKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_rt_pipeline_config_associations (StateObjectKey BLOB NOT NULL ,PipelineConfigKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(PipelineConfigKey) REFERENCES rt_pipeline_config(Key),UNIQUE(StateObjectKey, PipelineConfigKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_dxil_subobject_to_exports_associations (StateObjectKey BLOB NOT NULL ,DxilSubobjectToExportsAssociationKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(DxilSubobjectToExportsAssociationKey) REFERENCES dxil_subobject_to_exports_associations(Key),UNIQUE(StateObjectKey, DxilSubobjectToExportsAssociationKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_subobject_to_exports_associations (StateObjectKey BLOB NOT NULL ,SubobjectToExportsAssociationKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(SubobjectToExportsAssociationKey) REFERENCES subobject_to_exports_associations(Key),UNIQUE(StateObjectKey, SubobjectToExportsAssociationKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_generic_program_associations (StateObjectKey BLOB NOT NULL ,GenericProgramKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(GenericProgramKey) REFERENCES generic_programs(Key),UNIQUE(StateObjectKey, GenericProgramKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE so_to_work_graph_associations (StateObjectKey BLOB NOT NULL ,WorkGraphKey BLOB NOT NULL ,FOREIGN KEY(StateObjectKey) REFERENCES state_objects(Key),FOREIGN KEY(WorkGraphKey) REFERENCES work_graphs(Key),UNIQUE(StateObjectKey, WorkGraphKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE work_graph_to_entrypoint_node_id_associations (WorkGraphKey BLOB NOT NULL ,NodeIDKey BLOB NOT NULL ,FOREIGN KEY(WorkGraphKey) REFERENCES work_graphs(Key),FOREIGN KEY(NodeIDKey) REFERENCES node_ids(Key),UNIQUE(WorkGraphKey, NodeIDKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE workgraph_node_to_node_output_overrides_associations (WorkGraphNodeKey BLOB NOT NULL ,NodeOutputOverridesKey BLOB NOT NULL ,FOREIGN KEY(WorkGraphNodeKey) REFERENCES shader_nodes(Key),FOREIGN KEY(NodeOutputOverridesKey) REFERENCES node_output_overrides(Key),UNIQUE(WorkGraphNodeKey, NodeOutputOverridesKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE work_graph_to_work_graph_node_associations (WorkGraphKey BLOB NOT NULL ,WorkGraphNodeKey BLOB NOT NULL ,FOREIGN KEY(WorkGraphKey) REFERENCES work_graphs(Key),FOREIGN KEY(WorkGraphNodeKey) REFERENCES shader_nodes(Key),UNIQUE(WorkGraphKey, WorkGraphNodeKey))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE string_associations (OwningTableKey BLOB  ,Value TEXT NOT NULL ,UNIQUE(OwningTableKey, Value))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE groups (Key BLOB NOT NULL PRIMARY KEY , Version INTEGER NOT NULL ,PSOKey BLOB  ,SOKey BLOB  ,FOREIGN KEY(PSOKey) REFERENCES pipeline_states(Key),FOREIGN KEY(SOKey) REFERENCES state_objects(Key))");
	bSucceeded &= SqlExec(DB, "CREATE TABLE app_id (id INTEGER NOT NULL PRIMARY KEY , exe TEXT NOT NULL ,app_name TEXT NOT NULL ,engine_name TEXT  ,app_version INTEGER NOT NULL ,engine_version INTEGER NOT NULL )");
	bSucceeded &= SqlExec(DB, "CREATE UNIQUE INDEX so_to_dxil_lib_associations_partial_index ON so_to_dxil_lib_associations(StateObjectKey,DxilLibKey) WHERE ExportKey IS NULL");
	bSucceeded &= SqlExec(DB, "CREATE UNIQUE INDEX so_to_existing_so_associations_partial_index ON so_to_existing_so_associations(StateObjectKey,ExistingStateObjectKey) WHERE ExportKey IS NULL");
	bSucceeded &= SqlExec(DB, "CREATE UNIQUE INDEX string_associations_partial_index ON string_associations(Value) WHERE OwningTableKey IS NULL");
#if ASD_SQL_SODB_SCHEMA_V3
	bSucceeded &= SqlExec(DB, "CREATE UNIQUE INDEX features_unique_index ON features(feature_id, version)");
	bSucceeded &= SqlExec(DB, "CREATE INDEX groups_psokey_idx ON groups(PSOKey) WHERE PSOKey IS NOT NULL");
	bSucceeded &= SqlExec(DB, "CREATE INDEX groups_sokey_idx  ON groups(SOKey)  WHERE SOKey  IS NOT NULL");
#endif
	return bSucceeded;
}

void FSqlSODBFile::Cleanup()
{
	auto FinalizeStmt = [](sqlite3_stmt*& Stmt)
	{
		if (Stmt)
		{
			sqlite3_finalize(Stmt);
			Stmt = nullptr;
		}
	};

	FinalizeStmt(StmtGroup);
	FinalizeStmt(StmtRootSig);
	FinalizeStmt(StmtBytecode);
	FinalizeStmt(StmtPSO);
	FinalizeStmt(StmtPSO_Graphics);
	FinalizeStmt(StmtDepthStencilOp);
	FinalizeStmt(StmtDepthStencil);
	FinalizeStmt(StmtRTBlend);
	FinalizeStmt(StmtBlend);
	FinalizeStmt(StmtRasterizer);
	FinalizeStmt(StmtRTFormats);
	FinalizeStmt(StmtInputElement);
	FinalizeStmt(StmtInputLayoutAssoc);
}

bool FSqlSODBFile::Open(const FString& Path, ESODBOpenMode Mode)
{
	Close();
	FilePath = Path;
	OpenMode = Mode;

	if (!TryInitializeSqlite())
	{
		return false;
	}

	if (Mode == ESODBOpenMode::Write || Mode == ESODBOpenMode::WriteExisting)
	{
		if (Mode == ESODBOpenMode::Write && FPaths::FileExists(Path))
		{
			if (!IFileManager::Get().Delete(*Path))
			{
				UE_LOGF(LogASDTool, Error, "FSqlSODBFile::Open: cannot delete existing SODB: %ls", *Path);
				return false;
			}
		}
		else if (Mode == ESODBOpenMode::WriteExisting && !FPaths::FileExists(Path))
		{
			UE_LOGF(LogASDTool, Error, "FSqlSODBFile::Open: WriteExisting but file is missing: %ls", *Path);
			return false;
		}

		return BeginWrite(Path, /*bCreateSchema=*/ Mode == ESODBOpenMode::Write);
	}

	{
		// Immutable input needs no locking or auxiliary files in read-only UBA staging directories.
		// Forward slashes are required by SQLite's URI syntax on Windows.
		FString ReadUri = FString::Printf(TEXT("file:%s?immutable=1"),
			*Path.Replace(TEXT("\\"), TEXT("/")));
		int32 Result = sqlite3_open_v2(TCHAR_TO_UTF8(*ReadUri), &DB,
			SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr);
		if (Result != SQLITE_OK || !DB)
		{
			UE_LOGF(LogASDTool, Error, "Failed to open SQLite database '%ls': %s", *Path, sqlite3_errmsg(DB));
			if (DB)
			{
				sqlite3_close(DB);
				DB = nullptr;
			}
			return false;
		}
	}

	return true;
}

void FSqlSODBFile::SetApplicationDesc(const D3D12_APPLICATION_DESC& AppDesc)
{
	// Cache the app desc strings -- the pointers in AppDesc may not remain valid
	CachedAppDesc    = AppDesc;
	CachedExeFilename = AppDesc.pExeFilename ? AppDesc.pExeFilename : TEXT("");
	CachedAppName    = AppDesc.pName         ? AppDesc.pName        : TEXT("");
	CachedEngineName = AppDesc.pEngineName   ? AppDesc.pEngineName  : TEXT("");
}

bool FSqlSODBFile::WriteEntries(const TArray<FSODBEntry>& Entries)
{
	if (!DB || bWriteFailed || bWriteFinalized || sqlite3_get_autocommit(DB))
	{
		bWriteFailed = true;
		return false;
	}
	const int64 StartTime = FPlatformTime::Cycles64();
	bool bSucceeded = false;
	ON_SCOPE_EXIT
	{
		bWriteFailed |= !bSucceeded;
		FPlatformAtomics::InterlockedAdd(&WriteCycles, FPlatformTime::Cycles64() - StartTime);
	};

	for (const FSODBEntry& Entry : Entries)
	{
		// This writer only emits pipeline-state rows; partial programs go through the D3D12 SODB writer.
		if (Entry.EntryType == ESODBEntryType::Partial)
		{
			UE_LOGF(LogASDTool, Error, "SQLite SODB writer cannot store partial program entry key=%ls",
				*FString::FromHexBlob(Entry.Key.GetData(), Entry.Key.Num()));
			return false;
		}

		// Insert root signature (OR IGNORE deduplicates)
		uint8 RootSigKey[16] = {};
		if (Entry.RootSigBlob)
		{
			if (Entry.RootSigBlob->GetBufferSize() > MAX_int32)
			{
				return false;
			}
			HashToKey((const uint8*)Entry.RootSigBlob->GetBufferPointer(), Entry.RootSigBlob->GetBufferSize(), RootSigKey);
			sqlite3_bind_blob(StmtRootSig, 1, RootSigKey, 16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtRootSig, 2, Entry.RootSigBlob->GetBufferPointer(), (int)Entry.RootSigBlob->GetBufferSize(), SQLITE_STATIC);
			if (!ExecInsert(StmtRootSig, "root_signatures"))
			{
				return false;
			}
		}
		else if (Entry.RootSigData.Num() > 0)
		{
			// Fallback: SQLite-read entries populate RootSigData (bytes) but leave RootSigBlob null.
			HashToKey(Entry.RootSigData.GetData(), Entry.RootSigData.Num(), RootSigKey);
			sqlite3_bind_blob(StmtRootSig, 1, RootSigKey, 16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtRootSig, 2, Entry.RootSigData.GetData(), (int)Entry.RootSigData.Num(), SQLITE_STATIC);
			if (!ExecInsert(StmtRootSig, "root_signatures"))
			{
				return false;
			}
		}

		// PSO key: 16 bytes, zero-padded from Entry.Key (8-byte FXxHash64).
		uint8 FinalPSOKey[16] = {};
		FMemory::Memcpy(FinalPSOKey, Entry.Key.GetData(), FMath::Min(Entry.Key.Num(), 16));
		const void* RootSigKeyPtr  = (Entry.RootSigBlob || Entry.RootSigData.Num() > 0) ? RootSigKey : nullptr;
		const int   RootSigKeySize = (Entry.RootSigBlob || Entry.RootSigData.Num() > 0) ? 16 : 0;

		if (Entry.EntryType == ESODBEntryType::Graphics)
		{
			// Insert per-stage shader bytecode rows
			uint8 KeyVS[16] = {}, KeyPS[16] = {}, KeyGS[16] = {}, KeyMS[16] = {}, KeyAS[16] = {};
			const bool bHasVS = !Entry.StageDXBC[SF_Vertex].IsEmpty();
			const bool bHasPS = !Entry.StageDXBC[SF_Pixel].IsEmpty();
			const bool bHasGS = !Entry.StageDXBC[SF_Geometry].IsEmpty();
			const bool bHasMS = !Entry.StageDXBC[SF_Mesh].IsEmpty();
			const bool bHasAS = !Entry.StageDXBC[SF_Amplification].IsEmpty();
			if (!InsertShaderBytecode(StmtBytecode, Entry.StageDXBC[SF_Vertex], "VS", KeyVS) ||
				!InsertShaderBytecode(StmtBytecode, Entry.StageDXBC[SF_Pixel], "PS", KeyPS) ||
				!InsertShaderBytecode(StmtBytecode, Entry.StageDXBC[SF_Geometry], "GS", KeyGS) ||
				!InsertShaderBytecode(StmtBytecode, Entry.StageDXBC[SF_Mesh], "MS", KeyMS) ||
				!InsertShaderBytecode(StmtBytecode, Entry.StageDXBC[SF_Amplification], "AS", KeyAS))
			{
				return false;
			}

			// Extract FD3D12GraphicsPSOState from the stream we built above.
			// ReadBackGraphicsPSOState logs a warning if any expected subobjects are missing --
			// since we built this stream ourselves, a warning here indicates a bug in BuildGraphicsPipelineStateStream.
			FD3D12GraphicsPSOState State;
			FGraphicsStateKeys StateKeys;
			if (!ReadBackGraphicsPSOState(Entry.StreamData, State) ||
				!InsertGraphicsState(State, Entry.InputElements, StateKeys))
			{
				return false;
			}

			// Insert graphics pipeline state row with full FK references
			sqlite3_bind_blob(StmtPSO_Graphics,  1, FinalPSOKey,                            16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  2, RootSigKeyPtr,                          RootSigKeySize, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  3, bHasVS ? KeyVS : nullptr,               bHasVS ? 16 : 0, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  4, bHasPS ? KeyPS : nullptr,               bHasPS ? 16 : 0, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  5, bHasGS ? KeyGS : nullptr,               bHasGS ? 16 : 0, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  6, bHasMS ? KeyMS : nullptr,               bHasMS ? 16 : 0, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  7, bHasAS ? KeyAS : nullptr,               bHasAS ? 16 : 0, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  8, StateKeys.DepthStencilKey,              16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics,  9, StateKeys.RTFormatsKey,                 16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics, 10, StateKeys.BlendKey,                     16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics, 11, StateKeys.RasterizerKey,                16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO_Graphics, 12, StateKeys.bHasInputLayout ? StateKeys.InputLayoutKey : nullptr,
			                                         StateKeys.bHasInputLayout ? 16 : 0,       SQLITE_STATIC);
			sqlite3_bind_int(StmtPSO_Graphics,  13, (int32)State.SampleDesc.Count);
			sqlite3_bind_int(StmtPSO_Graphics,  14, (int32)State.SampleDesc.Quality);
			sqlite3_bind_int(StmtPSO_Graphics,  15, (int32)State.SampleMask);
			sqlite3_bind_int(StmtPSO_Graphics,  16, (int32)State.PrimitiveTopologyType);
			sqlite3_bind_int(StmtPSO_Graphics,  17, (int32)State.DSVFormat);
			sqlite3_bind_int(StmtPSO_Graphics,  18, 1); // NodeMask -- always 1 for single-GPU
			// IBStripCutValue: 0 for VS pipelines, NULL for MS pipelines (no index buffer)
			if (bHasMS)
			{
				sqlite3_bind_null(StmtPSO_Graphics, 19);
			}
			else
			{
				sqlite3_bind_int(StmtPSO_Graphics,  19, 0);
			}
			if (!ExecInsert(StmtPSO_Graphics, "pipeline_states graphics"))
			{
				return false;
			}
		}
		else
		{
			// Compute path -- insert single CS bytecode row
			uint8 BytecodeKey[16] = {};
			HashToKey(Entry.StageDXBC[SF_Compute].GetData(), Entry.StageDXBC[SF_Compute].Num(), BytecodeKey);
			sqlite3_bind_blob(StmtBytecode, 1, BytecodeKey, 16, SQLITE_STATIC);
			sqlite3_bind_text(StmtBytecode, 2, "CS", -1, SQLITE_STATIC);
			sqlite3_bind_blob(StmtBytecode, 3, Entry.StageDXBC[SF_Compute].GetData(), (int)Entry.StageDXBC[SF_Compute].Num(), SQLITE_STATIC);
			if (!ExecInsert(StmtBytecode, "shader_bytecode"))
			{
				return false;
			}

			sqlite3_bind_blob(StmtPSO, 1, FinalPSOKey,    16, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO, 2, RootSigKeyPtr,  RootSigKeySize, SQLITE_STATIC);
			sqlite3_bind_blob(StmtPSO, 3, BytecodeKey,    16, SQLITE_STATIC);
			if (!ExecInsert(StmtPSO, "pipeline_states compute"))
			{
				return false;
			}
		}

		// Insert group entry -- Key is 8-byte FXxHash64 (routing), PSOKey FK is 16-byte
		sqlite3_bind_blob(StmtGroup, 1, Entry.Key.GetData(), Entry.Key.Num(), SQLITE_STATIC);
		sqlite3_bind_blob(StmtGroup, 2, FinalPSOKey, 16, SQLITE_STATIC);
		sqlite3_bind_int64(StmtGroup, 3, Entry.Version);
		if (!ExecInsert(StmtGroup, "groups"))
		{
			return false;
		}
	}

	bSucceeded = true;
	return true;
}

bool FSqlSODBFile::ReadEntries(TArray<FSODBEntry>& OutEntries)
{
	OutEntries.Reset();
	bool bSucceeded = false;
	ON_SCOPE_EXIT
	{
		if (!bSucceeded)
		{
			OutEntries.Reset();
		}
	};
	if (!DB)
	{
		return false;
	}

	// This reader only understands pipeline states. Refuse databases holding state objects
	// (partial programs) rather than silently dropping them; only the D3D12 reader can enumerate those.
	{
		sqlite3_stmt* Stmt = nullptr;
		ON_SCOPE_EXIT
		{
			sqlite3_finalize(Stmt);
		};
		if (!SqlPrepare(DB, "SELECT COUNT(*) FROM groups WHERE SOKey IS NOT NULL", &Stmt)
			|| sqlite3_step(Stmt) != SQLITE_ROW)
		{
			return false;
		}
		const int64 NumStateObjects = sqlite3_column_int64(Stmt, 0);
		if (NumStateObjects > 0)
		{
			UE_LOGF(LogASDTool, Error, "SODB '%ls' contains %lld state object(s); only the D3D12 SODB reader supports them.",
				*FPaths::GetCleanFilename(FilePath), (long long)NumStateObjects);
			return false;
		}
	}

	// -------------------------------------------------------------------------
	// Compute PSOs -- ByteCode_CS IS NOT NULL
	// -------------------------------------------------------------------------
	{
		sqlite3_stmt* Stmt = nullptr;
		ON_SCOPE_EXIT
		{
			sqlite3_finalize(Stmt);
		};
		int32 StepResult = SQLITE_OK;
		SqlPrepare(DB, 
			"SELECT g.Key, g.Version, ps.ByteCode_CS, sb.Bytecode, ps.RootSignature, rs.value "
			"FROM groups g "
			"LEFT JOIN pipeline_states ps ON ps.Key = g.PSOKey "
			"LEFT JOIN shader_bytecode sb ON sb.Key = ps.ByteCode_CS "
			"LEFT JOIN root_signatures rs ON rs.Key = ps.RootSignature "
			"WHERE ps.ByteCode_CS IS NOT NULL",
			&Stmt);

		if (!Stmt)
		{
			return false;
		}

		while ((StepResult = sqlite3_step(Stmt)) == SQLITE_ROW)
		{
			FSODBEntry& Entry = OutEntries.Emplace_GetRef();

			int32 KeySize      = sqlite3_column_bytes(Stmt, 0);
			const void* KeyData = sqlite3_column_blob(Stmt, 0);
			if (KeyData && KeySize > 0)
			{
				Entry.Key.SetNumUninitialized(KeySize);
				FMemory::Memcpy(Entry.Key.GetData(), KeyData, KeySize);
			}

			Entry.Version = (uint32)sqlite3_column_int(Stmt, 1);

			int32 DXBCSize   = sqlite3_column_bytes(Stmt, 3);
			const void* DXBCPtr = sqlite3_column_blob(Stmt, 3);
			if (DXBCPtr && DXBCSize > 0)
			{
				Entry.StageDXBC[SF_Compute].SetNumUninitialized(DXBCSize);
				FMemory::Memcpy(Entry.StageDXBC[SF_Compute].GetData(), DXBCPtr, DXBCSize);
			}

			int32 RootSigSize   = sqlite3_column_bytes(Stmt, 5);
			const void* RootSigPtr = sqlite3_column_blob(Stmt, 5);
			if (RootSigPtr && RootSigSize > 0)
			{
				Entry.RootSigData.SetNumUninitialized(RootSigSize);
				FMemory::Memcpy(Entry.RootSigData.GetData(), RootSigPtr, RootSigSize);
			}

			// Build StreamData for the compute entry so CompileOnThread doesn't need to build it.
			// Stream layout: [SerializedRootSig][CS]
			if (Entry.StageDXBC[SF_Compute].Num() > 0)
			{
				if (Entry.RootSigData.Num() > 0)
				{
					CD3DX12_PIPELINE_STATE_STREAM_SERIALIZED_ROOT_SIGNATURE RootSigSub;
					RootSigSub = CD3DX12_SERIALIZED_ROOT_SIGNATURE_DESC(Entry.RootSigData.GetData(), (SIZE_T)Entry.RootSigData.Num());
					AppendSubobject(Entry.StreamData, RootSigSub);
				}

				CD3DX12_PIPELINE_STATE_STREAM_CS CSSub;
				CSSub = D3D12_SHADER_BYTECODE{ Entry.StageDXBC[SF_Compute].GetData(), (SIZE_T)Entry.StageDXBC[SF_Compute].Num() };
				AppendSubobject(Entry.StreamData, CSSub);
			}
		}

		if (StepResult != SQLITE_DONE)
		{
			UE_LOGF(LogASDTool, Error, "SODB compute read failed (%d): %s", StepResult, sqlite3_errmsg(DB));
			return false;
		}
	}

	// -------------------------------------------------------------------------
	// Graphics PSOs -- ByteCode_CS IS NULL, VS or MS present
	// Big JOIN across all state sub-tables to reconstruct FD3D12GraphicsPSOState
	// Columns:
	//   0  = g.Key
	//   1  = g.Version
	//   2  = rs.value (root sig)
	//   3  = sbVS.Bytecode
	//   4  = sbPS.Bytecode
	//   5  = sbGS.Bytecode
	//   6  = sbMS.Bytecode
	//   7  = sbAS.Bytecode
	//   8  = bd.AlphaToCoverageEnable
	//   9  = bd.IndependentBlendEnable
	//   10..17 = rtb0..7 per-RT blend (each expands to 10 fields -- we do 8 separate JOINs)
	//   ... see query below for exact column mapping
	// -------------------------------------------------------------------------
	{
		// To keep the query manageable, we fetch blend per-RT as sub-selects via aliases.
		// Each render_target_blend_descs join adds: BlendEnable,SrcBlend,DestBlend,BlendOp,
		//   SrcBlendAlpha,DestBlendAlpha,BlendOpAlpha,LogicOp,RenderTargetWriteMask,LogicOpEnable (10 cols)
		// Column layout after g.Key,g.Version,rs.value,sbVS..sbAS (8 cols = 0..7):
		//   8  = bd.AlphaToCoverageEnable
		//   9  = bd.IndependentBlendEnable
		//   10..19 = rtb0 (10 fields)
		//   20..29 = rtb1
		//   30..39 = rtb2
		//   40..49 = rtb3
		//   50..59 = rtb4
		//   60..69 = rtb5
		//   70..79 = rtb6
		//   80..89 = rtb7
		//   90 = rd.FillMode
		//   91 = rd.CullMode
		//   92 = rd.FrontCounterClockwise
		//   93 = rd.DepthBias (REAL)
		//   94 = rd.SlopeScaledDepthBias (REAL)
		//   95 = rd.DepthClipEnable
		//   96 = ds.DepthEnable
		//   97 = ds.DepthWriteMask
		//   98 = ds.DepthFunc
		//   99 = ds.StencilEnable
		//   100 = ds.DepthBoundsTestEnable
		//   101 = dso_front.StencilFailOp
		//   102 = dso_front.StencilDepthFailOp
		//   103 = dso_front.StencilPassOp
		//   104 = dso_front.StencilFunc
		//   105 = dso_front.StencilReadMask
		//   106 = dso_front.StencilWriteMask
		//   107 = dso_back.StencilFailOp
		//   108 = dso_back.StencilDepthFailOp
		//   109 = dso_back.StencilPassOp
		//   110 = dso_back.StencilFunc
		//   111 = dso_back.StencilReadMask
		//   112 = dso_back.StencilWriteMask
		//   113 = rtf.RTFormat0
		//   114 = rtf.RTFormat1
		//   115 = rtf.RTFormat2
		//   116 = rtf.RTFormat3
		//   117 = rtf.RTFormat4
		//   118 = rtf.RTFormat5
		//   119 = rtf.RTFormat6
		//   120 = rtf.RTFormat7
		//   121 = rtf.NumRenderTargets
		//   122 = ps.DSVFormat
		//   123 = ps.SampleDesc_Count
		//   124 = ps.SampleDesc_Quality
		//   125 = ps.SampleMask
		//   126 = ps.PrimitiveTopology
		//   127 = ps.InputLayout (FK blob -- used for second input element query)

		sqlite3_stmt* Stmt = nullptr;
		ON_SCOPE_EXIT
		{
			sqlite3_finalize(Stmt);
		};
		int32 StepResult = SQLITE_OK;
		SqlPrepare(DB, 
			"SELECT g.Key, g.Version, rs.value, "
			"sbVS.Bytecode, sbPS.Bytecode, sbGS.Bytecode, sbMS.Bytecode, sbAS.Bytecode, "
			"bd.AlphaToCoverageEnable, bd.IndependentBlendEnable, "
			// RT blend 0
			"rtb0.BlendEnable, rtb0.SrcBlend, rtb0.DestBlend, rtb0.BlendOp, rtb0.SrcBlendAlpha, rtb0.DestBlendAlpha, rtb0.BlendOpAlpha, rtb0.LogicOp, rtb0.RenderTargetWriteMask, rtb0.LogicOpEnable, "
			// RT blend 1
			"rtb1.BlendEnable, rtb1.SrcBlend, rtb1.DestBlend, rtb1.BlendOp, rtb1.SrcBlendAlpha, rtb1.DestBlendAlpha, rtb1.BlendOpAlpha, rtb1.LogicOp, rtb1.RenderTargetWriteMask, rtb1.LogicOpEnable, "
			// RT blend 2
			"rtb2.BlendEnable, rtb2.SrcBlend, rtb2.DestBlend, rtb2.BlendOp, rtb2.SrcBlendAlpha, rtb2.DestBlendAlpha, rtb2.BlendOpAlpha, rtb2.LogicOp, rtb2.RenderTargetWriteMask, rtb2.LogicOpEnable, "
			// RT blend 3
			"rtb3.BlendEnable, rtb3.SrcBlend, rtb3.DestBlend, rtb3.BlendOp, rtb3.SrcBlendAlpha, rtb3.DestBlendAlpha, rtb3.BlendOpAlpha, rtb3.LogicOp, rtb3.RenderTargetWriteMask, rtb3.LogicOpEnable, "
			// RT blend 4
			"rtb4.BlendEnable, rtb4.SrcBlend, rtb4.DestBlend, rtb4.BlendOp, rtb4.SrcBlendAlpha, rtb4.DestBlendAlpha, rtb4.BlendOpAlpha, rtb4.LogicOp, rtb4.RenderTargetWriteMask, rtb4.LogicOpEnable, "
			// RT blend 5
			"rtb5.BlendEnable, rtb5.SrcBlend, rtb5.DestBlend, rtb5.BlendOp, rtb5.SrcBlendAlpha, rtb5.DestBlendAlpha, rtb5.BlendOpAlpha, rtb5.LogicOp, rtb5.RenderTargetWriteMask, rtb5.LogicOpEnable, "
			// RT blend 6
			"rtb6.BlendEnable, rtb6.SrcBlend, rtb6.DestBlend, rtb6.BlendOp, rtb6.SrcBlendAlpha, rtb6.DestBlendAlpha, rtb6.BlendOpAlpha, rtb6.LogicOp, rtb6.RenderTargetWriteMask, rtb6.LogicOpEnable, "
			// RT blend 7
			"rtb7.BlendEnable, rtb7.SrcBlend, rtb7.DestBlend, rtb7.BlendOp, rtb7.SrcBlendAlpha, rtb7.DestBlendAlpha, rtb7.BlendOpAlpha, rtb7.LogicOp, rtb7.RenderTargetWriteMask, rtb7.LogicOpEnable, "
			// Rasterizer
			"rd.FillMode, rd.CullMode, rd.FrontCounterClockwise, rd.DepthBias, rd.SlopeScaledDepthBias, rd.DepthClipEnable, "
			// Depth stencil
			"ds.DepthEnable, ds.DepthWriteMask, ds.DepthFunc, ds.StencilEnable, ds.DepthBoundsTestEnable, "
			"dso_front.StencilFailOp, dso_front.StencilDepthFailOp, dso_front.StencilPassOp, dso_front.StencilFunc, dso_front.StencilReadMask, dso_front.StencilWriteMask, "
			"dso_back.StencilFailOp, dso_back.StencilDepthFailOp, dso_back.StencilPassOp, dso_back.StencilFunc, dso_back.StencilReadMask, dso_back.StencilWriteMask, "
			// RT formats
			"rtf.RTFormat0, rtf.RTFormat1, rtf.RTFormat2, rtf.RTFormat3, rtf.RTFormat4, rtf.RTFormat5, rtf.RTFormat6, rtf.RTFormat7, rtf.NumRenderTargets, "
			// DSV, sample, topology, input layout key
			"ps.DSVFormat, ps.SampleDesc_Count, ps.SampleDesc_Quality, ps.SampleMask, ps.PrimitiveTopology, ps.InputLayout "
			"FROM groups g "
			"LEFT JOIN pipeline_states ps ON ps.Key = g.PSOKey "
			"LEFT JOIN root_signatures rs ON rs.Key = ps.RootSignature "
			"LEFT JOIN shader_bytecode sbVS ON sbVS.Key = ps.ByteCode_VS "
			"LEFT JOIN shader_bytecode sbPS ON sbPS.Key = ps.ByteCode_PS "
			"LEFT JOIN shader_bytecode sbGS ON sbGS.Key = ps.ByteCode_GS "
			"LEFT JOIN shader_bytecode sbMS ON sbMS.Key = ps.ByteCode_MS "
			"LEFT JOIN shader_bytecode sbAS ON sbAS.Key = ps.ByteCode_AS "
			"LEFT JOIN blend_descs bd ON bd.Key = ps.BlendDesc "
			"LEFT JOIN render_target_blend_descs rtb0 ON rtb0.Key = bd.RenderTarget0 "
			"LEFT JOIN render_target_blend_descs rtb1 ON rtb1.Key = bd.RenderTarget1 "
			"LEFT JOIN render_target_blend_descs rtb2 ON rtb2.Key = bd.RenderTarget2 "
			"LEFT JOIN render_target_blend_descs rtb3 ON rtb3.Key = bd.RenderTarget3 "
			"LEFT JOIN render_target_blend_descs rtb4 ON rtb4.Key = bd.RenderTarget4 "
			"LEFT JOIN render_target_blend_descs rtb5 ON rtb5.Key = bd.RenderTarget5 "
			"LEFT JOIN render_target_blend_descs rtb6 ON rtb6.Key = bd.RenderTarget6 "
			"LEFT JOIN render_target_blend_descs rtb7 ON rtb7.Key = bd.RenderTarget7 "
			"LEFT JOIN rasterizer_descs rd ON rd.Key = ps.RasterizerDesc "
			"LEFT JOIN depth_stencil_descs ds ON ds.Key = ps.DepthStencilDesc "
			"LEFT JOIN depth_stencil_op_descs dso_front ON dso_front.Key = ds.FrontFace "
			"LEFT JOIN depth_stencil_op_descs dso_back  ON dso_back.Key  = ds.BackFace "
			"LEFT JOIN render_target_formats rtf ON rtf.Key = ps.RenderTargetFormats "
			"WHERE ps.ByteCode_CS IS NULL AND (ps.ByteCode_VS IS NOT NULL OR ps.ByteCode_MS IS NOT NULL)",
			&Stmt);

		if (Stmt)
		{
			while ((StepResult = sqlite3_step(Stmt)) == SQLITE_ROW)
			{
				FSODBEntry& Entry = OutEntries.Emplace_GetRef();
				Entry.EntryType = ESODBEntryType::Graphics;

				// Key + version
				int32 KeySize      = sqlite3_column_bytes(Stmt, 0);
				const void* KeyData = sqlite3_column_blob(Stmt, 0);
				if (KeyData && KeySize > 0)
				{
					Entry.Key.SetNumUninitialized(KeySize);
					FMemory::Memcpy(Entry.Key.GetData(), KeyData, KeySize);
				}
				Entry.Version = (uint32)sqlite3_column_int(Stmt, 1);

				// Root signature
				int32 RootSigSize   = sqlite3_column_bytes(Stmt, 2);
				const void* RootSigPtr = sqlite3_column_blob(Stmt, 2);
				if (RootSigPtr && RootSigSize > 0)
				{
					Entry.RootSigData.SetNumUninitialized(RootSigSize);
					FMemory::Memcpy(Entry.RootSigData.GetData(), RootSigPtr, RootSigSize);
				}

				// Per-stage DXBC (cols 3-7 = VS, PS, GS, MS, AS)
				const struct { EShaderFrequency Freq; int Col; } ShaderCols[] = {
					{ SF_Vertex,        3 },
					{ SF_Pixel,         4 },
					{ SF_Geometry,      5 },
					{ SF_Mesh,          6 },
					{ SF_Amplification, 7 },
				};
				for (const auto& SC : ShaderCols)
				{
					int32 Size = sqlite3_column_bytes(Stmt, SC.Col);
					const void* Ptr = sqlite3_column_blob(Stmt, SC.Col);
					if (Ptr && Size > 0)
					{
						Entry.StageDXBC[SC.Freq].SetNumUninitialized(Size);
						FMemory::Memcpy(Entry.StageDXBC[SC.Freq].GetData(), Ptr, Size);
					}
				}

				// Reconstruct FD3D12GraphicsPSOState from SQL columns. Stored on the entry
				// itself so the shared-memory writer can publish it without re-deriving from
				// the (pointer-bearing) StreamData.
				FD3D12GraphicsPSOState& State = Entry.GraphicsState;

				// Blend (cols 8-89)
				State.BlendDesc.AlphaToCoverageEnable  = sqlite3_column_int(Stmt, 8)  != 0;
				State.BlendDesc.IndependentBlendEnable = sqlite3_column_int(Stmt, 9)  != 0;

				for (int32 RTIdx = 0; RTIdx < 8; ++RTIdx)
				{
					const int BaseCol = 10 + RTIdx * 10;
					D3D12_RENDER_TARGET_BLEND_DESC& RT = State.BlendDesc.RenderTarget[RTIdx];
					RT.BlendEnable          = sqlite3_column_int(Stmt, BaseCol + 0) != 0;
					RT.SrcBlend             = (D3D12_BLEND)sqlite3_column_int(Stmt, BaseCol + 1);
					RT.DestBlend            = (D3D12_BLEND)sqlite3_column_int(Stmt, BaseCol + 2);
					RT.BlendOp              = (D3D12_BLEND_OP)sqlite3_column_int(Stmt, BaseCol + 3);
					RT.SrcBlendAlpha        = (D3D12_BLEND)sqlite3_column_int(Stmt, BaseCol + 4);
					RT.DestBlendAlpha       = (D3D12_BLEND)sqlite3_column_int(Stmt, BaseCol + 5);
					RT.BlendOpAlpha         = (D3D12_BLEND_OP)sqlite3_column_int(Stmt, BaseCol + 6);
					RT.LogicOp              = (D3D12_LOGIC_OP)sqlite3_column_int(Stmt, BaseCol + 7);
					RT.RenderTargetWriteMask = (UINT8)sqlite3_column_int(Stmt, BaseCol + 8);
					RT.LogicOpEnable        = sqlite3_column_int(Stmt, BaseCol + 9) != 0;
				}

				// Rasterizer (cols 90-95)
				State.RasterizerDesc.FillMode              = (D3D12_FILL_MODE)sqlite3_column_int(Stmt, 90);
				State.RasterizerDesc.CullMode              = (D3D12_CULL_MODE)sqlite3_column_int(Stmt, 91);
				State.RasterizerDesc.FrontCounterClockwise = sqlite3_column_int(Stmt, 92) != 0;
				State.RasterizerDesc.DepthBias             = FMath::FloorToInt((float)sqlite3_column_double(Stmt, 93) * (float)(1 << 24));
				State.RasterizerDesc.SlopeScaledDepthBias  = (float)sqlite3_column_double(Stmt, 94);
				State.RasterizerDesc.DepthClipEnable       = sqlite3_column_int(Stmt, 95) != 0;

				// Depth stencil (cols 96-112)
				State.DepthStencilDesc.DepthEnable           = sqlite3_column_int(Stmt, 96) != 0;
				State.DepthStencilDesc.DepthWriteMask        = (D3D12_DEPTH_WRITE_MASK)sqlite3_column_int(Stmt, 97);
				State.DepthStencilDesc.DepthFunc             = (D3D12_COMPARISON_FUNC)sqlite3_column_int(Stmt, 98);
				State.DepthStencilDesc.StencilEnable         = sqlite3_column_int(Stmt, 99) != 0;
				State.DepthStencilDesc.DepthBoundsTestEnable = sqlite3_column_int(Stmt, 100) != 0;
				State.DepthStencilDesc.StencilReadMask       = (UINT8)sqlite3_column_int(Stmt, 105);
				State.DepthStencilDesc.StencilWriteMask      = (UINT8)sqlite3_column_int(Stmt, 106);

				State.DepthStencilDesc.FrontFace.StencilFailOp      = (D3D12_STENCIL_OP)sqlite3_column_int(Stmt, 101);
				State.DepthStencilDesc.FrontFace.StencilDepthFailOp = (D3D12_STENCIL_OP)sqlite3_column_int(Stmt, 102);
				State.DepthStencilDesc.FrontFace.StencilPassOp      = (D3D12_STENCIL_OP)sqlite3_column_int(Stmt, 103);
				State.DepthStencilDesc.FrontFace.StencilFunc        = (D3D12_COMPARISON_FUNC)sqlite3_column_int(Stmt, 104);

				State.DepthStencilDesc.BackFace.StencilFailOp      = (D3D12_STENCIL_OP)sqlite3_column_int(Stmt, 107);
				State.DepthStencilDesc.BackFace.StencilDepthFailOp = (D3D12_STENCIL_OP)sqlite3_column_int(Stmt, 108);
				State.DepthStencilDesc.BackFace.StencilPassOp      = (D3D12_STENCIL_OP)sqlite3_column_int(Stmt, 109);
				State.DepthStencilDesc.BackFace.StencilFunc        = (D3D12_COMPARISON_FUNC)sqlite3_column_int(Stmt, 110);

				// RT formats (cols 113-121)
				State.RTFormats.NumRenderTargets = (UINT)sqlite3_column_int(Stmt, 121);
				for (int32 i = 0; i < 8; ++i)
				{
					State.RTFormats.RTFormats[i] = (DXGI_FORMAT)sqlite3_column_int(Stmt, 113 + i);
				}

				// DSV, sample, topology (cols 122-126)
				State.DSVFormat            = (DXGI_FORMAT)sqlite3_column_int(Stmt, 122);
				State.SampleDesc.Count     = (UINT)sqlite3_column_int(Stmt, 123);
				State.SampleDesc.Quality   = (UINT)sqlite3_column_int(Stmt, 124);
				State.SampleMask           = (UINT)sqlite3_column_int(Stmt, 125);
				State.PrimitiveTopologyType = (D3D12_PRIMITIVE_TOPOLOGY_TYPE)sqlite3_column_int(Stmt, 126);

				// Input layout key (col 127) -- fetch elements via second query
				TArray<D3D12_INPUT_ELEMENT_DESC> InputElements;
				int32 InputLayoutKeySize   = sqlite3_column_bytes(Stmt, 127);
				const void* InputLayoutKey = sqlite3_column_blob(Stmt, 127);

				if (InputLayoutKey && InputLayoutKeySize > 0)
				{
					// Fetch all input elements associated with this layout key
					sqlite3_stmt* ElemStmt = nullptr;
					ON_SCOPE_EXIT
					{
						sqlite3_finalize(ElemStmt);
					};
					SqlPrepare(DB, 
						"SELECT ie.SemanticIndex, ie.Format, ie.InputSlot, ie.AlignedByteOffset, ie.InputSlotClass, ie.InstanceDataStepRate "
						"FROM input_layout_to_input_element_associations assoc "
						"JOIN input_element_descs ie ON ie.Key = assoc.InputElementKey "
						"WHERE assoc.InputLayoutKey = ? "
						"ORDER BY ie.InputSlot, ie.AlignedByteOffset, ie.SemanticIndex",
						&ElemStmt);

					if (!ElemStmt)
					{
						return false;
					}
					{
						sqlite3_bind_blob(ElemStmt, 1, InputLayoutKey, InputLayoutKeySize, SQLITE_STATIC);
						int32 ElementResult = SQLITE_OK;
						while ((ElementResult = sqlite3_step(ElemStmt)) == SQLITE_ROW)
						{
							D3D12_INPUT_ELEMENT_DESC& Elem = InputElements.AddDefaulted_GetRef();
							Elem.SemanticName         = kAssumedInputSemanticName;
							Elem.SemanticIndex        = (UINT)sqlite3_column_int(ElemStmt, 0);
							Elem.Format               = (DXGI_FORMAT)sqlite3_column_int(ElemStmt, 1);
							Elem.InputSlot            = (UINT)sqlite3_column_int(ElemStmt, 2);
							Elem.AlignedByteOffset    = (UINT)sqlite3_column_int(ElemStmt, 3);
							Elem.InputSlotClass       = (D3D12_INPUT_CLASSIFICATION)sqlite3_column_int(ElemStmt, 4);
							Elem.InstanceDataStepRate = (UINT)sqlite3_column_int(ElemStmt, 5);
						}
						if (ElementResult != SQLITE_DONE)
						{
							UE_LOGF(LogASDTool, Error, "SODB input element read failed (%d)", ElementResult);
							return false;
						}
					}
				}

				// Build the full pipeline state stream from the reconstructed state.
				TArrayView<const uint8> StageViews[SF_NumGraphicsFrequencies];
				for (int32 s = 0; s < SF_NumGraphicsFrequencies; ++s)
				{
					StageViews[s] = Entry.StageDXBC[s];
				}
				if (BuildGraphicsPipelineStateStream(State,
					Entry.RootSigData.GetData(), Entry.RootSigData.Num(),
					StageViews,
					Entry.StreamData))
				{
					// Move InputElements into the entry, then append INPUT_LAYOUT pointing at the stable location
					Entry.InputElements = MoveTemp(InputElements);
					AppendInputLayoutSubobject(Entry.StreamData, Entry.InputElements);
				}
				else
				{
					return false;
				}
			}

			if (StepResult != SQLITE_DONE)
			{
				UE_LOGF(LogASDTool, Error, "SODB graphics read failed (%d): %s", StepResult, sqlite3_errmsg(DB));
				return false;
			}
		}
		else
		{
			return false;
		}
	}

	int32 NumCompute  = 0;
	int32 NumGraphics = 0;
	for (const FSODBEntry& E : OutEntries)
	{
		if (E.EntryType == ESODBEntryType::Graphics)
		{
			++NumGraphics;
		}
		else
		{
			++NumCompute;
		}
	}
	UE_LOGF(LogASDTool, Verbose, "  Read %d PSO entries from SODB (SQLite): %d compute, %d graphics -- %ls",
		OutEntries.Num(), NumCompute, NumGraphics, *FPaths::GetCleanFilename(FilePath));
	bSucceeded = true;
	return true;
}

bool FSqlSODBFile::FinalizeWrite()
{
	if (!DB || bWriteFailed || OpenMode == ESODBOpenMode::Read)
	{
		return false;
	}
	if (bWriteFinalized)
	{
		return true;
	}
	bool bSucceeded = false;
	ON_SCOPE_EXIT
	{
		bWriteFailed |= !bSucceeded;
		if (!bSucceeded && !sqlite3_get_autocommit(DB))
		{
			SqlExec(DB, "ROLLBACK");
		}
	};
	if (sqlite3_get_autocommit(DB))
	{
		return false;
	}
	Cleanup();

	// Write app_id using cached desc
	const D3D12_APPLICATION_DESC& AppDesc = CachedAppDesc;
	uint64 AppVersion =
		((uint64)AppDesc.Version.VersionParts[0] << 48) |
		((uint64)AppDesc.Version.VersionParts[1] << 32) |
		((uint64)AppDesc.Version.VersionParts[2] << 16) |
		 (uint64)AppDesc.Version.VersionParts[3];
	uint64 EngineVersion =
		((uint64)AppDesc.EngineVersion.VersionParts[0] << 48) |
		((uint64)AppDesc.EngineVersion.VersionParts[1] << 32) |
		((uint64)AppDesc.EngineVersion.VersionParts[2] << 16) |
		 (uint64)AppDesc.EngineVersion.VersionParts[3];

	sqlite3_stmt* AppStmt = nullptr;
	SqlPrepare(DB, "INSERT OR REPLACE INTO app_id (id, exe, app_name, engine_name, app_version, engine_version) VALUES (0, ?, ?, ?, ?, ?)", &AppStmt);
	if (!AppStmt)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		sqlite3_finalize(AppStmt);
	};
	{
		sqlite3_bind_text(AppStmt, 1, TCHAR_TO_UTF8(*CachedExeFilename), -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(AppStmt, 2, TCHAR_TO_UTF8(*CachedAppName),     -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(AppStmt, 3, TCHAR_TO_UTF8(*CachedEngineName),  -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(AppStmt, 4, (int64)AppVersion);
		sqlite3_bind_int64(AppStmt, 5, (int64)EngineVersion);
		if (!ExecInsert(AppStmt, "app_id"))
		{
			return false;
		}
	}

	if (!SqlExec(DB, "COMMIT"))
	{
		return false;
	}
	bWriteFinalized = true;
	bSucceeded = true;
	return true;
}

void FSqlSODBFile::Close()
{
	if (!DB)
	{
		return;
	}
	Cleanup();
	// Cleanup must never publish a failed or unchecked write.
	if (!sqlite3_get_autocommit(DB))
	{
		SqlExec(DB, "ROLLBACK");
	}
	sqlite3_close(DB);
	DB = nullptr;
}

double FSqlSODBFile::GetWriteTimeSeconds() const
{
	return FPlatformTime::ToSeconds64(WriteCycles);
}

} // namespace ASDTool
