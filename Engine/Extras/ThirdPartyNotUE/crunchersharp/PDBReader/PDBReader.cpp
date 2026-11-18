#include "PDBReader.h"
#include "MemoryMappedFile.h"
#include "TypeTable.h"

#include <new>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
#include <deque>

#include "raw_pdb/PDB.h"
#include "raw_pdb/PDB_RawFile.h"
#include "raw_pdb/PDB_InfoStream.h"
#include "raw_pdb/PDB_IPIStream.h"
#include "raw_pdb/PDB_TPIStream.h"
#include "raw_pdb/PDB_DBIStream.h"
#include "raw_pdb/PDB_ModuleSymbolStream.h"
#include "raw_pdb/PDB_ModuleLineStream.h"
#include "raw_pdb/Foundation/PDB_PointerUtil.h"

#include <unordered_map>

enum class EModifierFlags : uint16_t
{
	None = 0x0,
	Const = 0x1,
	Volatile = 0x2,
	Unaligned = 0x4,
};

struct FRecordBasicInfo
{
	const char* Name = nullptr;
	uint64_t Size = 0;
	uint32_t RelatedRecord = 0;
	EModifierFlags Modifiers = EModifierFlags::None;
	PDB::CodeView::TPI::TypeRecordKind Kind = (PDB::CodeView::TPI::TypeRecordKind)0;
};

namespace PrimitiveTypes
{
	const FRecordBasicInfo Unknown = {"UNKNOWN", 0, 0};
	const FRecordBasicInfo None = { "NONE", 0, 0};
	const FRecordBasicInfo Void[] = {
		{"void", 0, 0},
		{"void*", 2, 0},
		{"void*", 4, 0},
		{"void*", 4, 0},
		{"void*", 4, 0},
		{"void*", 4, 0},
		{"void*", 8, 0},
	};
	const FRecordBasicInfo Hresult[] = {
		{"HRESULT", 4, 0},
		{"HRESULT*", 2, 0},
		{"HRESULT*", 4, 0},
		{"HRESULT*", 4, 0},
		{"HRESULT*", 4, 0},
		{"HRESULT*", 4, 0},
		{"HRESULT*", 8, 0},
	};
	const FRecordBasicInfo Int8[] = {
		{"int8", 1, 0},
		{"int8*", 2, 0},
		{"int8*", 4, 0},
		{"int8*", 4, 0},
		{"int8*", 4, 0},
		{"int8*", 4, 0},
		{"int8*", 8, 0},
	};
	const FRecordBasicInfo Uint8[] = {
		{"uint8", 1, 0},
		{"uint8*", 2, 0},
		{"uint8*", 4, 0},
		{"uint8*", 4, 0},
		{"uint8*", 4, 0},
		{"uint8*", 4, 0},
		{"uint8*", 8, 0},
	};
	const FRecordBasicInfo Int16[] = {
		{"int16", 2, 0},
		{"int16*", 2, 0},
		{"int16*", 4, 0},
		{"int16*", 4, 0},
		{"int16*", 4, 0},
		{"int16*", 4, 0},
		{"int16*", 8, 0},
	};
	const FRecordBasicInfo Uint16[] = {
		{"uint16", 2, 0},
		{"uint16*", 2, 0},
		{"uint16*", 4, 0},
		{"uint16*", 4, 0},
		{"uint16*", 4, 0},
		{"uint16*", 4, 0},
		{"uint16*", 8, 0},
	};
	const FRecordBasicInfo Int32[] = {
		{"int32", 4, 0},
		{"int32*", 2, 0},
		{"int32*", 4, 0},
		{"int32*", 4, 0},
		{"int32*", 4, 0},
		{"int32*", 4, 0},
		{"int32*", 8, 0},
	};
	const FRecordBasicInfo Uint32[] = {
		{"uint32", 4, 0},
		{"uint32*", 2, 0},
		{"uint32*", 4, 0},
		{"uint32*", 4, 0},
		{"uint32*", 4, 0},
		{"uint32*", 4, 0},
		{"uint32*", 8, 0},
	};
	const FRecordBasicInfo Int64[] = {
		{"int64", 8, 0},
		{"int64*", 2, 0},
		{"int64*", 4, 0},
		{"int64*", 4, 0},
		{"int64*", 4, 0},
		{"int64*", 4, 0},
		{"int64*", 8, 0},
	};
	const FRecordBasicInfo Uint64[] = {
		{"uint64", 8, 0},
		{"uint64*", 2, 0},
		{"uint64*", 4, 0},
		{"uint64*", 4, 0},
		{"uint64*", 4, 0},
		{"uint64*", 4, 0},
		{"uint64*", 8, 0},
	};
	const FRecordBasicInfo Bool8[] = {
		{"bool", 1, 0},
		{"bool*", 2, 0},
		{"bool*", 4, 0},
		{"bool*", 4, 0},
		{"bool*", 4, 0},
		{"bool*", 4, 0},
		{"bool*", 8, 0},
	};
	const FRecordBasicInfo Bool16[] = {
		{"bool16", 2, 0},
		{"bool16*", 2, 0},
		{"bool16*", 4, 0},
		{"bool16*", 4, 0},
		{"bool16*", 4, 0},
		{"bool16*", 4, 0},
		{"bool16*", 8, 0},
	};
	const FRecordBasicInfo Bool32[] = {
		{"bool32", 4, 0},
		{"bool32*", 2, 0},
		{"bool32*", 4, 0},
		{"bool32*", 4, 0},
		{"bool32*", 4, 0},
		{"bool32*", 4, 0},
		{"bool32*", 8, 0},
	};
	const FRecordBasicInfo Bool64[] = {
		{"bool64", 8, 0},
		{"bool64*", 2, 0},
		{"bool64*", 4, 0},
		{"bool64*", 4, 0},
		{"bool64*", 4, 0},
		{"bool64*", 4, 0},
		{"bool64*", 8, 0},
	};
	const FRecordBasicInfo Float[] = {
		{"float", 4, 0},
		{"float*", 2, 0},
		{"float*", 4, 0},
		{"float*", 4, 0},
		{"float*", 4, 0},
		{"float*", 4, 0},
		{"float*", 8, 0},
	};
	const FRecordBasicInfo Double[] = {
		{"double", 8, 0},
		{"double*", 2, 0},
		{"double*", 4, 0},
		{"double*", 4, 0},
		{"double*", 4, 0},
		{"double*", 4, 0},
		{"double*", 8, 0},
	};
	const FRecordBasicInfo Char[] = {
		{"char", 1, 0},
		{"char*", 2, 0},
		{"char*", 4, 0},
		{"char*", 4, 0},
		{"char*", 4, 0},
		{"char*", 4, 0},
		{"char*", 8, 0},
	};
	const FRecordBasicInfo Wchar[] = {
		{"wchar", 2, 0},
		{"wchar*", 2, 0},
		{"wchar*", 4, 0},
		{"wchar*", 4, 0},
		{"wchar*", 4, 0},
		{"wchar*", 4, 0},
		{"wchar*", 8, 0},
	};
}

namespace TPIHelpers
{
	FRecordBasicInfo GetPrimitiveTypeBasicInfo(uint32_t typeIndex)
	{
		uint64_t sizeField = typeIndex & 0x7;
		uint64_t typeField = (typeIndex >> 4) & 0xf;
		uint64_t modeField = (typeIndex >> 8) & 0x7; // For pointers only 

		bool isPointer = true;
		uint32_t pointerSize = 0;

		// Pointers
		switch (modeField)
		{
			case 1:
				pointerSize = 2;
				break;
			case 2:
			case 3:
			case 4:
			case 5:
				pointerSize = 4;
				break;
			case 6:
				pointerSize = 8;
				break;
			case 0:
			default:
				isPointer = false;
				break;
		}

		switch (typeField)
		{
			default: return PrimitiveTypes::Unknown;
			// "special"
			case 0: 
			{
				switch (sizeField)
				{
					case 0: return PrimitiveTypes::None;
					case 1: // Absolute symbol
					case 2: // Segment
						return PrimitiveTypes::Unknown; 
					case 3: return PrimitiveTypes::Void[modeField];
					case 4: // 8 byte currency valye
					case 5: // near basic string
					case 6: // far basic string
					case 7: // untranslated legacy type
					default:
						return PrimitiveTypes::Unknown;
					case 8: return PrimitiveTypes::Hresult[modeField];
				}
			}
			// Signed integer
			case 1:
				switch (sizeField)
				{
					default: return PrimitiveTypes::Unknown;
					case 0: return PrimitiveTypes::Int8[modeField];
					case 1: return PrimitiveTypes::Int16[modeField];
					case 2: return PrimitiveTypes::Int32[modeField];
					case 3: return PrimitiveTypes::Int64[modeField];
				}
			// Unsigned integer
			case 2:
				switch (sizeField)
				{
					default: return PrimitiveTypes::Unknown;
					case 0: return PrimitiveTypes::Uint8[modeField];
					case 1: return PrimitiveTypes::Uint16[modeField];
					case 2: return PrimitiveTypes::Uint32[modeField];
					case 3: return PrimitiveTypes::Uint64[modeField];
				}
			// Boolean
			case 3:
				switch (sizeField)
				{
					default: return PrimitiveTypes::Unknown;
					case 0: return PrimitiveTypes::Bool8[modeField];
					case 1: return PrimitiveTypes::Bool16[modeField];
					case 2: return PrimitiveTypes::Bool32[modeField];
					case 3: return PrimitiveTypes::Bool64[modeField];
				}
			// real (float?)
			case 4:
				switch (sizeField)
				{
					default: return PrimitiveTypes::Unknown;
					case 0: return PrimitiveTypes::Float[modeField];
					case 1: return PrimitiveTypes::Double[modeField];
					case 2: // 80 bit 
					case 3: // 128 bit
					case 4: // 28 bit
						return PrimitiveTypes::Unknown;
				}
			// complex
			case 5:
				return PrimitiveTypes::Unknown;
			// special 2
			case 6:
				switch (sizeField)
				{
					default:
					case 0: // Bit
					case 1: // Pascal CHAR
						return PrimitiveTypes::Unknown;
				}
				break;
			// real int 
			case 7:
				switch (sizeField)
				{
					default: return PrimitiveTypes::Unknown;
					case 0: return PrimitiveTypes::Char[modeField];
					case 1: return PrimitiveTypes::Wchar[modeField];
					case 2: return PrimitiveTypes::Int16[modeField];
					case 3: return PrimitiveTypes::Uint16[modeField];
					case 4: return PrimitiveTypes::Int32[modeField];
					case 5: return PrimitiveTypes::Uint32[modeField];
					case 6: return PrimitiveTypes::Int64[modeField];
					case 7: return PrimitiveTypes::Uint64[modeField];
				}
		}
	}

	uint64_t GetPrimitiveTypeSize(uint32_t typeIndex)
	{
		return GetPrimitiveTypeBasicInfo(typeIndex).Size;
	}
}

// Forward declarations
static const char* GetLeafName(const char* data, PDB::CodeView::TPI::TypeRecordKind kind);

// Helper functions for extracting function signatures
namespace SignatureHelpers
{
	// Get the size of a leaf value
	static uint8_t GetLeafSize(PDB::CodeView::TPI::TypeRecordKind kind)
	{
		if (kind < PDB::CodeView::TPI::TypeRecordKind::LF_NUMERIC)
		{
			return sizeof(PDB::CodeView::TPI::TypeRecordKind);
		}

		switch (kind)
		{
		case PDB::CodeView::TPI::TypeRecordKind::LF_CHAR:
			return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint8_t);
		case PDB::CodeView::TPI::TypeRecordKind::LF_USHORT:
		case PDB::CodeView::TPI::TypeRecordKind::LF_SHORT:
			return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint16_t);
		case PDB::CodeView::TPI::TypeRecordKind::LF_LONG:
		case PDB::CodeView::TPI::TypeRecordKind::LF_ULONG:
			return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint32_t);
		case PDB::CodeView::TPI::TypeRecordKind::LF_QUADWORD:
		case PDB::CodeView::TPI::TypeRecordKind::LF_UQUADWORD:
			return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint64_t);
		default:
			return 0;
		}
	}

	// Get type name string from a type index
	static std::string GetTypeName(const TypeTable& typeTable, uint32_t typeIndex)
	{
		uint8_t pointerLevel = 0;
		const PDB::CodeView::TPI::Record* referencedType = nullptr;

		auto typeIndexBegin = typeTable.GetFirstTypeIndex();
		if (typeIndex < typeIndexBegin)
		{
			// Handle primitive types
			auto basicInfo = TPIHelpers::GetPrimitiveTypeBasicInfo(typeIndex);
			if (basicInfo.Name)
				return std::string(basicInfo.Name);
			return "unknown_primitive";
		}

		auto typeRecord = typeTable.GetTypeRecord(typeIndex);
		if (!typeRecord)
			return "unknown_type";

		using PDB::CodeView::TPI::TypeRecordKind;

		switch (typeRecord->header.kind)
		{
		case TypeRecordKind::LF_POINTER:
			{
				std::string underlyingType = GetTypeName(typeTable, typeRecord->data.LF_POINTER.utype);
				return underlyingType + "*";
			}
		case TypeRecordKind::LF_MODIFIER:
			{
				std::string modifiedType = GetTypeName(typeTable, typeRecord->data.LF_MODIFIER.type);
				if (typeRecord->data.LF_MODIFIER.attr.MOD_const)
					return "const " + modifiedType;
				else if (typeRecord->data.LF_MODIFIER.attr.MOD_volatile)
					return "volatile " + modifiedType;
				return modifiedType;
			}
		case TypeRecordKind::LF_CLASS:
		case TypeRecordKind::LF_STRUCTURE:
			{
				const char* leafName = GetLeafName(typeRecord->data.LF_CLASS.data, typeRecord->data.LF_CLASS.lfEasy.kind);
				return std::string(leafName);
			}
		case TypeRecordKind::LF_UNION:
			{
				const char* leafName = GetLeafName(typeRecord->data.LF_UNION.data, static_cast<TypeRecordKind>(0));
				return std::string(leafName);
			}
		case TypeRecordKind::LF_ENUM:
			return std::string(typeRecord->data.LF_ENUM.name);
		case TypeRecordKind::LF_ARRAY:
			{
				std::string elementType = GetTypeName(typeTable, typeRecord->data.LF_ARRAY.elemtype);
				return elementType + "[]";
			}
		default:
			return "unknown_type";
		}
	}

	// Build parameter list string from LF_ARGLIST
	static std::string GetParameterList(const TypeTable& typeTable, const PDB::CodeView::TPI::Record* argListRecord)
	{
		if (!argListRecord)
			return "";

		// Verify this is actually an arglist record
		if (argListRecord->header.kind != PDB::CodeView::TPI::TypeRecordKind::LF_ARGLIST)
			return "";

		if (argListRecord->data.LF_ARGLIST.count == 0)
			return "";

		std::string result;
		for (size_t i = 0; i < argListRecord->data.LF_ARGLIST.count; i++)
		{
			if (i > 0)
				result += ", ";

			std::string typeName = GetTypeName(typeTable, argListRecord->data.LF_ARGLIST.arg[i]);
			// Ensure we never have empty type names in parameter list
			if (typeName.empty())
				typeName = "unknown";
			result += typeName;
		}
		return result;
	}

	// Extract function signature from LF_MFUNCTION record
	static bool GetMethodSignature(const TypeTable& typeTable, const PDB::CodeView::TPI::Record* methodRecord, std::string& outReturnType, std::string& outParameters)
	{
		if (!methodRecord || methodRecord->header.kind != PDB::CodeView::TPI::TypeRecordKind::LF_MFUNCTION)
			return false;

		// Get return type - handle potential failures
		outReturnType = GetTypeName(typeTable, methodRecord->data.LF_MFUNCTION.rvtype);
		if (outReturnType.empty())
			outReturnType = "void";  // Default to void if we can't resolve the type

		// Get parameters - initialize to empty string
		outParameters = "";
		if (methodRecord->data.LF_MFUNCTION.parmcount > 0)
		{
			auto argListRecord = typeTable.GetTypeRecord(methodRecord->data.LF_MFUNCTION.arglist);
			if (argListRecord)
			{
				outParameters = GetParameterList(typeTable, argListRecord);
				// Validate the parameter string - if it's empty but we have params, something went wrong
				if (outParameters.empty())
					outParameters = "...";  // Indicate parameters exist but couldn't be resolved
			}
			else
			{
				// Failed to get arglist - indicate we have parameters but can't show them
				outParameters = "...";
			}
		}

		// Check if this is a const method by looking at the thistype modifier
		auto thisTypeRecord = typeTable.GetTypeRecord(methodRecord->data.LF_MFUNCTION.thistype);
		if (thisTypeRecord && thisTypeRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_MODIFIER)
		{
			if (thisTypeRecord->data.LF_MODIFIER.attr.MOD_const)
			{
				if (!outParameters.empty())
					outParameters += " const";
				else
					outParameters = "const";
			}
		}

		return true;
	}
}

// String buffer management for returning C strings
// IMPORTANT: Use std::deque instead of std::vector because deque never invalidates
// pointers/references to existing elements when adding new elements, whereas vector
// reallocates and invalidates all pointers when it grows beyond capacity.
namespace StringBuffers
{
	// Thread-local: each thread keeps its own buffer so that ClearStrings() on one
	// thread never invalidates char* pointers that another thread has not yet marshaled.
	thread_local std::deque<std::string> g_StringBuffer;

	const char* AllocateString(const std::string& str)
	{
		g_StringBuffer.push_back(str);
		return g_StringBuffer.back().c_str();
	}

	void ClearStrings()
	{
		g_StringBuffer.clear();
	}
}

struct FSourceLocation
{
	std::string File;
	uint32_t Line;
};

struct PDBHandle
{
	PDBHandle(MemoryMappedFile::Handle handle, PDB::RawFile rawFile);
	~PDBHandle();

	// Order matters! Members are destroyed in REVERSE order of declaration
	// Dependencies: TPIStream needs RawFile, RawFile needs FileHandle
	// So destruction order should be: TypeTablePtr -> TPIStream -> RawFile -> FileHandle
	TypeTable* TypeTablePtr;
	PDB::TPIStream TPIStream;
	PDB::RawFile RawFile;
	MemoryMappedFile::Handle FileHandle;

	// Built by BuildFunctionSourceLocations; keyed by "FullClassName::FunctionName"
	std::unordered_map<std::string, FSourceLocation> FunctionSourceLocations;

	// Built by BuildTypeSourceLocations; keyed by fully-qualified UDT name (e.g. "FMyStruct")
	std::unordered_map<std::string, FSourceLocation> TypeSourceLocations;
};

PDBHandle::PDBHandle(MemoryMappedFile::Handle handle, PDB::RawFile rawFile)
: TypeTablePtr(nullptr)
, TPIStream() // Default construct
, RawFile(std::move(rawFile))
, FileHandle(handle)
{
	// CRITICAL: Create TPIStream AFTER RawFile is moved into member
	// This ensures TPIStream's internal pointers reference the member RawFile, not the parameter
	TPIStream = PDB::CreateTPIStream(RawFile);

	// Create TypeTable AFTER TPIStream is created
	TypeTablePtr = new TypeTable(TPIStream);
}

PDBHandle::~PDBHandle()
{
	// Destruction order is critical:
	// 1. Delete TypeTable first (it references TPIStream's data)
	delete TypeTablePtr;
	TypeTablePtr = nullptr;

	// 2. Close FileHandle before TPIStream destructor runs
	//    TPIStream member destructor will run automatically after this,
	//    but it should only clean up internal state, not access file memory
	MemoryMappedFile::Close(FileHandle);

	// 3. TPIStream destructor runs automatically (member destructor)
}

extern "C" PDBREADER_API PDBHandle* LoadPDB(const wchar_t* path)
{
	MemoryMappedFile::Handle pdbFile = MemoryMappedFile::Open(path);
	if (!pdbFile.baseAddress)
	{
		return nullptr;
	}

	if (PDB::ValidateFile(pdbFile.baseAddress, pdbFile.len) != PDB::ErrorCode::Success)
	{
		MemoryMappedFile::Close(pdbFile);
		return nullptr;
	}

	PDB::RawFile rawPdbFile = PDB::CreateRawFile(pdbFile.baseAddress);
	if (PDB::HasValidDBIStream(rawPdbFile) != PDB::ErrorCode::Success)
	{
		MemoryMappedFile::Close(pdbFile);
		return nullptr;
	}

	const PDB::InfoStream infoStream(rawPdbFile);
	if (infoStream.UsesDebugFastLink())
	{
		MemoryMappedFile::Close(pdbFile);
		return nullptr;
	}

	if (PDB::HasValidTPIStream(rawPdbFile) != PDB::ErrorCode::Success)
	{
		MemoryMappedFile::Close(pdbFile);
		return nullptr;
	}

	// Don't create TPIStream here! PDBHandle constructor will create it from the member RawFile
	PDBHandle* handle = new PDBHandle(pdbFile, std::move(rawPdbFile));
	return handle;
}

extern "C" PDBREADER_API void ClosePDB(PDBHandle* handle)
{
	// Clear string buffer to free all accumulated strings
	StringBuffers::ClearStrings();
	delete handle;
}

extern "C" PDBREADER_API int64_t CountStructures(PDBHandle* handle)
{
	int64_t count = 0;
	for (const PDB::CodeView::TPI::Record* record : handle->TypeTablePtr->GetTypeRecords())
	{
		if (record->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_STRUCTURE)
		{
			if (record->data.LF_CLASS.property.fwdref)
				continue;

			const PDB::CodeView::TPI::Record* typeRecord = handle->TypeTablePtr->GetTypeRecord(record->data.LF_CLASS.field);
			if (!typeRecord)
				continue;

			++count;
		}
	}
	return count;
}


static uint8_t GetLeafSize(PDB::CodeView::TPI::TypeRecordKind kind)
{
	if (kind < PDB::CodeView::TPI::TypeRecordKind::LF_NUMERIC)
	{
		// No leaf can have an index less than LF_NUMERIC (0x8000)
		// so word is the value...
		return sizeof(PDB::CodeView::TPI::TypeRecordKind);
	}

	switch (kind)
	{
	case PDB::CodeView::TPI::TypeRecordKind::LF_CHAR:
		return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint8_t);

	case PDB::CodeView::TPI::TypeRecordKind::LF_USHORT:
	case PDB::CodeView::TPI::TypeRecordKind::LF_SHORT:
		return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint16_t);

	case PDB::CodeView::TPI::TypeRecordKind::LF_LONG:
	case PDB::CodeView::TPI::TypeRecordKind::LF_ULONG:
		return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint32_t);

	case PDB::CodeView::TPI::TypeRecordKind::LF_QUADWORD:
	case PDB::CodeView::TPI::TypeRecordKind::LF_UQUADWORD:
		return sizeof(PDB::CodeView::TPI::TypeRecordKind) + sizeof(uint64_t);

	default:
		printf("Error! 0x%04x bogus type encountered, aborting...\n", PDB_AS_UNDERLYING(kind));
	}
	return 0;
}

static size_t GetStructureSizeSize(PDB::CodeView::TPI::TypeRecordKind kind)
{
	if (kind < PDB::CodeView::TPI::TypeRecordKind::LF_NUMERIC)
	{
		// No leaf can have an index less than LF_NUMERIC (0x8000)
		// so word is the value...
		return 0;
	}

	switch (kind)
	{
	case PDB::CodeView::TPI::TypeRecordKind::LF_CHAR:
		return sizeof(uint8_t);

	case PDB::CodeView::TPI::TypeRecordKind::LF_USHORT:
	case PDB::CodeView::TPI::TypeRecordKind::LF_SHORT:
		return sizeof(uint16_t);

	case PDB::CodeView::TPI::TypeRecordKind::LF_LONG:
	case PDB::CodeView::TPI::TypeRecordKind::LF_ULONG:
		return sizeof(uint32_t);

	case PDB::CodeView::TPI::TypeRecordKind::LF_QUADWORD:
	case PDB::CodeView::TPI::TypeRecordKind::LF_UQUADWORD:
		return sizeof(uint64_t);

	default:
		printf("Error! 0x%04x bogus type encountered, aborting...\n", PDB_AS_UNDERLYING(kind));
	}
	return 0;
}

static uint64_t GetStructureSize(const char* data, PDB::CodeView::TPI::TypeRecordKind kind)
{
	size_t sizeSize = GetStructureSizeSize(kind);
	if (sizeSize == 0)
	{
		return *reinterpret_cast<const uint16_t*>(data);
	}

	const char* sizePtr = &data[GetLeafSize(kind) - sizeSize];
	switch (sizeSize)
	{
	case 1: return *reinterpret_cast<const uint8_t*>(sizePtr);
	case 2: return *reinterpret_cast<const uint16_t*>(sizePtr);
	case 4: return *reinterpret_cast<const uint32_t*>(sizePtr);
	case 8: return *reinterpret_cast<const uint64_t*>(sizePtr);
	default: return 0;
	}
}

static const char* GetLeafName(const char* data, PDB::CodeView::TPI::TypeRecordKind kind)
{
	return &data[GetLeafSize(kind)];
}

struct FNumericLeaf
{
	PDB::CodeView::TPI::TypeRecordKind Kind;
	union Value
	{
		uint64_t UnsignedInt;
		int64_t SignedInt;
	} Value;

	FNumericLeaf(PDB::CodeView::TPI::TypeRecordKind kind, uint64_t value)
	: Kind(kind)
	{
		Value.UnsignedInt = value;
	}

	size_t GetSkipSize() const
	{
		switch (Kind)
		{
		case PDB::CodeView::TPI::TypeRecordKind::LF_CHAR:
			return sizeof(uint8_t);

		case PDB::CodeView::TPI::TypeRecordKind::LF_USHORT:
		case PDB::CodeView::TPI::TypeRecordKind::LF_SHORT:
			return sizeof(uint16_t);

		case PDB::CodeView::TPI::TypeRecordKind::LF_LONG:
		case PDB::CodeView::TPI::TypeRecordKind::LF_ULONG:
			return sizeof(uint32_t);

		case PDB::CodeView::TPI::TypeRecordKind::LF_QUADWORD:
		case PDB::CodeView::TPI::TypeRecordKind::LF_UQUADWORD:
			return sizeof(uint64_t);
		}
		return 0;
	}
};


FNumericLeaf ReadNumericLeaf(const uint8_t*& address)
{
	using PDB::CodeView::TPI::TypeRecordKind;
	uint16_t size = *reinterpret_cast<const uint16_t*>(address);
	if (size < (uint16_t)TypeRecordKind::LF_NUMERIC)
	{
		address = reinterpret_cast<const uint8_t*>(address) + sizeof(uint16_t);
		return FNumericLeaf(TypeRecordKind::LF_NUMERIC, size);
	}
	address += sizeof(uint16_t);
	FNumericLeaf leaf(TypeRecordKind::LF_NUMERIC, size);
	TypeRecordKind kind = (TypeRecordKind)size;
	switch (kind)
	{
	default:
		PDB_ASSERT(false, "Unrecognized numeric leaf kind %X", size);
		return FNumericLeaf(TypeRecordKind::LF_NUMERIC, 0);
	case TypeRecordKind::LF_CHAR:
		leaf = FNumericLeaf(kind, *reinterpret_cast<const int8_t*>(address));
		break;
	case TypeRecordKind::LF_SHORT:
		leaf = FNumericLeaf(kind, *reinterpret_cast<const int16_t*>(address));
		break;
	case TypeRecordKind::LF_USHORT:
		leaf = FNumericLeaf(kind, *reinterpret_cast<const uint16_t*>(address));
		break;
	case TypeRecordKind::LF_LONG:
		leaf = FNumericLeaf(kind, *reinterpret_cast<const int32_t*>(address));
		break;
	case TypeRecordKind::LF_ULONG:
		leaf = FNumericLeaf(kind, *reinterpret_cast<const uint32_t*>(address));
		break;
	case TypeRecordKind::LF_QUADWORD:
		leaf = FNumericLeaf(kind, *reinterpret_cast<const int64_t*>(address));
		break;
	case TypeRecordKind::LF_UQUADWORD:
		leaf = FNumericLeaf(kind, *reinterpret_cast<const uint64_t*>(address));
		break;
	case TypeRecordKind::LF_REAL32:
	case TypeRecordKind::LF_REAL64:
	case TypeRecordKind::LF_REAL48:
	case TypeRecordKind::LF_REAL80:
	case TypeRecordKind::LF_REAL128:
		PDB_ASSERT(false, "Floating point leaves unimplemented");
		break;
	case TypeRecordKind::LF_COMPLEX32:
	case TypeRecordKind::LF_COMPLEX64:
	case TypeRecordKind::LF_COMPLEX80:
	case TypeRecordKind::LF_COMPLEX128:
		PDB_ASSERT(false, "Complex leaves unsupported");
		break;
	case TypeRecordKind::LF_VARSTRING:
		PDB_ASSERT(false, "Varstring leaves unsupported");
		break;
	}
	address += leaf.GetSkipSize();
	return leaf;
}

FNumericLeaf ReadNumericLeaf(const void*& address)
{
	return ReadNumericLeaf(reinterpret_cast<const uint8_t*&>(address));
}

extern "C" void GetTypeRecordsInfo(
	PDBHandle* handle,
	const void*** OutRecords,
	uint64_t* OutRecordCount,
	uint32_t* OutTypeIndexBegin,
	uint32_t* OutTypeIndexEnd
)
{
	TypeTable* typeTable = handle->TypeTablePtr;
	*OutRecords = (const void**)typeTable->GetTypeRecords().begin();
	*OutRecordCount = typeTable->GetTypeRecords().GetLength();
	*OutTypeIndexBegin = typeTable->GetFirstTypeIndex();
	*OutTypeIndexEnd = typeTable->GetLastTypeIndex();
}

// Recursion to other referenced types can be problematic here as they may be forward declarations
// e.g. an LF_MODIFIER may point to the forward decl version of an LF_CLASS
extern "C" void GetBasicTypeInfo(PDBHandle* handle, uint32_t index, FRecordBasicInfo* outInfo)
{
	using PDB::CodeView::TPI::TypeRecordKind;
	using namespace TPIHelpers;

	const PDB::CodeView::TPI::Record* record = handle->TypeTablePtr->GetTypeRecord(index);
	if (!record)
	{
		*outInfo = GetPrimitiveTypeBasicInfo(index);
		return;
	}

	const PDB::CodeView::TPI::Record* underlyingRecord = nullptr;
	FRecordBasicInfo underlyingInfo;
	const uint8_t* data = nullptr;
	outInfo->Kind = record->header.kind;
	switch (record->header.kind)
	{
	default:
		PDB_ASSERT(false, "Unknown record kind %X", static_cast<unsigned int>(record->header.kind));
		return;
	case TypeRecordKind::LF_MFUNCTION:
		outInfo->Name = "MEMBER FUNCTION";
		return;
	case TypeRecordKind::LF_PROCEDURE:
		outInfo->Name = "FUNCTION"; // TODO: proper names for function ptrs 
		return;
	case TypeRecordKind::LF_VTSHAPE:
		return;
	case TypeRecordKind::LF_STRUCTURE:
	case TypeRecordKind::LF_CLASS:
		outInfo->Name = GetLeafName(record->data.LF_CLASS.data, record->data.LF_CLASS.lfEasy.kind);
		outInfo->Size = GetStructureSize(record->data.LF_CLASS.data, record->data.LF_CLASS.lfEasy.kind);
		outInfo->RelatedRecord = record->data.LF_CLASS.field;
		return;
	case TypeRecordKind::LF_POINTER:
		outInfo->RelatedRecord = record->data.LF_POINTER.utype;
		outInfo->Size = record->data.LF_POINTER.attr.size;
		return;
	case TypeRecordKind::LF_MODIFIER:
		outInfo->RelatedRecord = record->data.LF_MODIFIER.type;
		outInfo->Modifiers = *reinterpret_cast<const EModifierFlags*>(&record->data.LF_MODIFIER.attr);
		return;
	case TypeRecordKind::LF_ENUM:
		outInfo->Name = record->data.LF_ENUM.name;
		outInfo->RelatedRecord = record->data.LF_ENUM.utype;
		if (record->data.LF_ENUM.utype < 0x1000)
			// Primitive type index - use GetPrimitiveTypeSize
			outInfo->Size = GetPrimitiveTypeSize(record->data.LF_ENUM.utype);
		else
		{
			// Non-primitive underlying type (e.g. LF_MODIFIER wrapping a primitive) - recurse
			FRecordBasicInfo underlyingInfo = {};
			GetBasicTypeInfo(handle, record->data.LF_ENUM.utype, &underlyingInfo);
			outInfo->Size = underlyingInfo.Size;
		}
		return;
	case TypeRecordKind::LF_ARRAY:
		outInfo->RelatedRecord = record->data.LF_ARRAY.elemtype;
		data = reinterpret_cast<const uint8_t*>(record->data.LF_ARRAY.data);
		outInfo->Size = ReadNumericLeaf(data).Value.UnsignedInt;
		outInfo->Name = reinterpret_cast<const char*>(data);
		return;
	case TypeRecordKind::LF_UNION:
		outInfo->Name = GetLeafName(record->data.LF_UNION.data, static_cast<PDB::CodeView::TPI::TypeRecordKind>(0));
		outInfo->Size = GetStructureSize(record->data.LF_UNION.data, static_cast<PDB::CodeView::TPI::TypeRecordKind>(0));
		outInfo->RelatedRecord = record->data.LF_UNION.field;
		return;
	}
}

template<typename T>
const uint8_t* AlignUp(const uint8_t* address)
{
	uintptr_t ptr = (uintptr_t)address;
	ptr = (ptr + (sizeof(uint32_t) - 1)) & (0 - sizeof(uint32_t));
	return reinterpret_cast<const uint8_t*>(ptr);
}

const uint8_t* SkipFieldListEntry(const PDB::CodeView::TPI::FieldList& entry)
{
	using PDB::CodeView::TPI::TypeRecordKind;
	const uint8_t* Addr = nullptr;
	volatile static bool bLog = false;
	switch (entry.kind)
	{
	default:
		PDB_ASSERT(false, "Unknown record kind %X", static_cast<unsigned int>(entry.kind));
		return 0;
	case TypeRecordKind::LF_MEMBER:
		Addr = reinterpret_cast<const uint8_t*>(&entry.data.LF_MEMBER.offset);
		ReadNumericLeaf(Addr);
		Addr += strlen((const char*)Addr) + 1; // ? Name should be length prefixed 
		return AlignUp<uint32_t>(Addr);
	case TypeRecordKind::LF_NESTTYPE:
		Addr = reinterpret_cast<const uint8_t*>(entry.data.LF_NESTTYPE.name);
		Addr += strlen((const char*)Addr) + 1;
		return AlignUp<uint32_t>(Addr);
	case TypeRecordKind::LF_STMEMBER:
		Addr = reinterpret_cast<const uint8_t*>(entry.data.LF_STMEMBER.name);
		Addr += strlen((const char*)Addr) + 1;
		return AlignUp<uint32_t>(Addr);
	case TypeRecordKind::LF_METHOD:
		Addr = reinterpret_cast<const uint8_t*>(entry.data.LF_METHOD.name);
		Addr += strlen((const char*)Addr) + 1;
		return AlignUp<uint32_t>(Addr);
	case TypeRecordKind::LF_ONEMETHOD:
		Addr = reinterpret_cast<const uint8_t*>(&entry.data.LF_ONEMETHOD.vbaseoff);
		switch (static_cast<PDB::CodeView::TPI::MethodProperty>(entry.data.LF_ONEMETHOD.attributes.mprop))
		{
		case PDB::CodeView::TPI::MethodProperty::Intro:
		case PDB::CodeView::TPI::MethodProperty::PureIntro:
			Addr += sizeof(uint32_t);
		}
		Addr += strlen((const char*)Addr) + 1;
		return AlignUp<uint32_t>(Addr);
	case TypeRecordKind::LF_BCLASS:
		Addr = reinterpret_cast<const uint8_t*>(&entry.data.LF_BCLASS.offset);
		ReadNumericLeaf(Addr);
		return AlignUp<uint32_t>(Addr);
	case TypeRecordKind::LF_VFUNCTAB:
		Addr = reinterpret_cast<const uint8_t*>(&entry.data.LF_VFUNCTAB) + sizeof(entry.data.LF_VFUNCTAB);
		return AlignUp<uint32_t>(Addr);
	case TypeRecordKind::LF_IVBCLASS:
	case TypeRecordKind::LF_VBCLASS:
		Addr = reinterpret_cast<const uint8_t*>(&entry.data.LF_VBCLASS.vbpOffset);
		ReadNumericLeaf(Addr);
		ReadNumericLeaf(Addr);
		return AlignUp<uint32_t>(Addr);

	}
}

struct FWalkFieldListOperations 
{
	template<typename T>
	void Visit(const T&){}
};

template<typename Operations = FWalkFieldListOperations>
void WalkFieldList(PDBHandle* handle, const PDB::CodeView::TPI::Record* record, Operations& op)
{
	TypeTable* typeTable = handle->TypeTablePtr;

	using PDB::CodeView::TPI::TypeRecordKind;
	const uint8_t* fieldData = reinterpret_cast<const uint8_t*>(&record->data.LF_FIELD.list);
	const uint8_t* dataEnd = fieldData + (record->header.size - sizeof(uint16_t));
	while(fieldData < dataEnd)
	{
		const auto* fieldRecord = reinterpret_cast<const PDB::CodeView::TPI::FieldList*>(fieldData);
		if (fieldRecord->kind == TypeRecordKind::LF_INDEX)
		{
			const PDB::CodeView::TPI::Record* newRecord = typeTable->GetTypeRecord(fieldRecord->data.LF_INDEX.type);
			WalkFieldList(handle, newRecord, op);
			return;
		}

		fieldData = SkipFieldListEntry(*fieldRecord);
		switch (fieldRecord->kind)
		{
		default:
			PDB_ASSERT(false, "Unknown record kind %X", static_cast<unsigned int>(fieldRecord->kind));
			return;
		case TypeRecordKind::LF_MEMBER:
			op.Visit(fieldRecord, fieldRecord->data.LF_MEMBER);
			break;
		case TypeRecordKind::LF_NESTTYPE:
			op.Visit(fieldRecord, fieldRecord->data.LF_NESTTYPE);
			break;
		case TypeRecordKind::LF_STMEMBER:
			op.Visit(fieldRecord, fieldRecord->data.LF_STMEMBER);
			break;
		case TypeRecordKind::LF_METHOD:
		case TypeRecordKind::LF_METHOD_ST:
			op.Visit(fieldRecord, fieldRecord->data.LF_METHOD);
			break;
		case TypeRecordKind::LF_ONEMETHOD:
		case TypeRecordKind::LF_ONEMETHOD_ST:
			op.Visit(fieldRecord, fieldRecord->data.LF_ONEMETHOD);
			break;
		case TypeRecordKind::LF_BCLASS:
			op.Visit(fieldRecord, fieldRecord->data.LF_BCLASS);
			break;
		case TypeRecordKind::LF_IVBCLASS:
		case TypeRecordKind::LF_VBCLASS:
			op.Visit(fieldRecord, fieldRecord->data.LF_VBCLASS);
			break;
		case TypeRecordKind::LF_VFUNCTAB:
			op.Visit(fieldRecord, fieldRecord->data.LF_VFUNCTAB);
			break;
		}
	}
}

struct FStructFieldCounts
{
	uint32_t NumDataMembers = 0;
	uint32_t NumFunctionMembers = 0;
};

struct FFieldCountingOperations
{
	using LF_MEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_MEMBER);
	using LF_NESTTYPE = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_NESTTYPE);
	using LF_STMEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_STMEMBER);
	using LF_METHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_METHOD);
	using LF_ONEMETHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_ONEMETHOD);
	using LF_BCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_BCLASS);
	using LF_VBCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VBCLASS);
	using LF_VFUNCTAB = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VFUNCTAB);

	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_MEMBER&) { ++Count.NumDataMembers; }
	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_NESTTYPE&) {}
	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_STMEMBER&) {}
	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_METHOD& data)	{ Count.NumFunctionMembers += data.count; }
	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_ONEMETHOD&) { ++Count.NumFunctionMembers; }
	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_BCLASS&) { ++Count.NumDataMembers; }
	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_VBCLASS&) { }
	void Visit(const PDB::CodeView::TPI::FieldList*, const LF_VFUNCTAB&) { ++Count.NumDataMembers; }

	FStructFieldCounts Count;
};

extern "C" PDBREADER_API void CountNumFields(
	PDBHandle* handle,
	const void* fieldListRecord,
	FStructFieldCounts* outNumFields
)
{
	const PDB::CodeView::TPI::Record* record = reinterpret_cast<const PDB::CodeView::TPI::Record*>(fieldListRecord);
	FFieldCountingOperations op;
	WalkFieldList(handle, record, op);
	*outNumFields = op.Count;
}

struct FFieldAddressOperations
{
	using LF_MEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_MEMBER);
	using LF_NESTTYPE = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_NESTTYPE);
	using LF_STMEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_STMEMBER);
	using LF_METHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_METHOD);
	using LF_ONEMETHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_ONEMETHOD);
	using LF_BCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_BCLASS);
	using LF_VBCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VBCLASS);
	using LF_VFUNCTAB = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VFUNCTAB);

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_MEMBER&) { *(Pointers++) = Entry; }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_NESTTYPE&) { *(Pointers++) = Entry; }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_STMEMBER&) { *(Pointers++) = Entry; }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_METHOD&) { *(Pointers++) = Entry; }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_ONEMETHOD&) { *(Pointers++) = Entry; }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_BCLASS&) { *(Pointers++) = Entry; }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_VBCLASS&) { *(Pointers++) = Entry; }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_VFUNCTAB&) { *(Pointers++) = Entry; }

	const void** Pointers;
	FFieldAddressOperations(const void** inOutPointers)
	: Pointers(inOutPointers)
	{
	}
};

extern "C" PDBREADER_API void GetFieldRecords(
	PDBHandle* handle,
	const void* fieldListRecord,
	const void** inOutPointers,
	int32_t numPointers
)
{
	const PDB::CodeView::TPI::Record* record = reinterpret_cast<const PDB::CodeView::TPI::Record*>(fieldListRecord);
	FFieldAddressOperations op(inOutPointers);
	WalkFieldList(handle, record, op);
}

enum class DataMemberFlags
{
	None = 0x0,
	IsVtable = 0x1,
	IsBitfield = 0x2,
	IsBaseClass = 0x4,
};

static DataMemberFlags operator|(DataMemberFlags a, DataMemberFlags b)
{
	return (DataMemberFlags)((int32_t)a | (int32_t)b);
}

struct FDataMemberInfo
{
	const char* Name;
	uint64_t Offset;
	uint32_t TypeIndex;
	DataMemberFlags Flags;
	uint32_t BitPosition;
	uint32_t BitSize;
};


struct FReadDataMemberOperations
{
	using LF_MEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_MEMBER);
	using LF_NESTTYPE = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_NESTTYPE);
	using LF_STMEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_STMEMBER);
	using LF_METHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_METHOD);
	using LF_ONEMETHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_ONEMETHOD);
	using LF_BCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_BCLASS);
	using LF_VBCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VBCLASS);
	using LF_VFUNCTAB = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VFUNCTAB);

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_NESTTYPE&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_STMEMBER&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_METHOD&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_ONEMETHOD&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_VBCLASS&) { }

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_MEMBER& data) 
	{ 
		FDataMemberInfo& outInfo = *(MemberInfos++);

		const uint8_t* addr = reinterpret_cast<const uint8_t*>(data.offset);
		FNumericLeaf offset = ReadNumericLeaf(addr);
		outInfo.Offset = offset.Value.UnsignedInt; // Shouldn't need to deal with signed int64 offset?
		outInfo.Name = reinterpret_cast<const char*>(addr);
		outInfo.TypeIndex = data.index;
		outInfo.Flags = DataMemberFlags::None;

		if (data.index >= PDB->TypeTablePtr->GetFirstTypeIndex())
		{
			using PDB::CodeView::TPI::TypeRecordKind;
			const PDB::CodeView::TPI::Record* typeRecord = PDB->TypeTablePtr->GetTypeRecord(data.index);
			switch (typeRecord->header.kind)
			{
			// TODO: other type sizes 
			case TypeRecordKind::LF_BITFIELD:
				outInfo.Flags = outInfo.Flags | DataMemberFlags::IsBitfield;
				outInfo.BitPosition = typeRecord->data.LF_BITFIELD.position;
				outInfo.BitSize = typeRecord->data.LF_BITFIELD.length;
				outInfo.TypeIndex = typeRecord->data.LF_BITFIELD.type;
				break;
			}
		}
	}

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_BCLASS& data) 
	{ 
		FDataMemberInfo& outInfo = *(MemberInfos++);

		const uint8_t* addr = reinterpret_cast<const uint8_t*>(data.offset);
		FNumericLeaf offset = ReadNumericLeaf(addr);
		outInfo.Offset = offset.Value.UnsignedInt; // Shouldn't need to deal with signed int64 offset?
		outInfo.Name = nullptr;
		outInfo.TypeIndex = data.index;
		outInfo.Flags = DataMemberFlags::IsBaseClass;
	}

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_VFUNCTAB& data) 
	{
		FDataMemberInfo& outInfo = *(MemberInfos++);

		outInfo.Offset = 0;
		outInfo.Name = nullptr;
		outInfo.TypeIndex = data.type;
		outInfo.Flags = DataMemberFlags::IsVtable;
	}

	PDBHandle* PDB;
	FDataMemberInfo* MemberInfos;

	FReadDataMemberOperations(PDBHandle* pdbHandle, FDataMemberInfo* inOutMemberInfos)
	: PDB(pdbHandle)
	, MemberInfos(inOutMemberInfos)
	{
	}
};

extern "C" PDBREADER_API void ReadDataMembers(
	PDBHandle* handle,
	const void* fieldListRecord,
	FDataMemberInfo* outMembers
	)
{
	const PDB::CodeView::TPI::Record* record = reinterpret_cast<const PDB::CodeView::TPI::Record*>(fieldListRecord);
	FReadDataMemberOperations op(handle, outMembers);
	WalkFieldList(handle, record, op);
}

enum class FunctionMemberFlags
{
	None = 0x0,
	Virtual = 0x1,
	Static = 0x2,
	Const = 0x4,
	Pure = 0x8,
	Intro = 0x10,
};

static FunctionMemberFlags operator|(FunctionMemberFlags a, FunctionMemberFlags b)
{
	return (FunctionMemberFlags)((int32_t)a | (int32_t)b);
}

struct FFunctionMemberInfo
{
	const char* Name;
	uint32_t TypeIndex;
	FunctionMemberFlags Flags;
	const char* ReturnType;
	const char* Parameters;
};

struct FReadFunctionMemberOperations
{
	using LF_MEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_MEMBER);
	using LF_NESTTYPE = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_NESTTYPE);
	using LF_STMEMBER = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_STMEMBER);
	using LF_METHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_METHOD);
	using LF_ONEMETHOD = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_ONEMETHOD);
	using LF_BCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_BCLASS);
	using LF_VBCLASS = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VBCLASS);
	using LF_VFUNCTAB = decltype(std::declval<PDB::CodeView::TPI::FieldList>().data.LF_VFUNCTAB);

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_MEMBER&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_NESTTYPE&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_STMEMBER&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_BCLASS&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_VBCLASS&) { }
	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_VFUNCTAB&) { }

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_METHOD& data)
	{
		// LF_METHOD references an LF_METHODLIST which contains multiple overloads
		// Process ALL overloads - important for constructors which often have multiple overloads!
		const PDB::CodeView::TPI::Record* methodListRecord = PDB->TypeTablePtr->GetTypeRecord(data.mList);
		if (!methodListRecord)
			return;

		// Parse method list - it's a series of LF_METHODLIST entries
		const uint8_t* methodData = reinterpret_cast<const uint8_t*>(&methodListRecord->data.LF_METHODLIST.mList);
		size_t offsetInMethodList = 0;

		using PDB::CodeView::TPI::MethodProperty;
		using PDB::CodeView::TPI::MethodListEntry;

		// Process ALL overloads
		for (size_t i = 0; i < data.count; ++i)
		{
			// Use the proper MethodListEntry structure instead of manual parsing
			const MethodListEntry* entry = reinterpret_cast<const MethodListEntry*>(methodData + offsetInMethodList);
			size_t entrySize = 2 * sizeof(uint32_t); // attributes (2 bytes) + pad (2 bytes) + index (4 bytes)

			uint32_t typeIndex = entry->index;
			MethodProperty methodProp = static_cast<MethodProperty>(entry->attributes.mprop);

			FFunctionMemberInfo& outInfo = *(FunctionInfos++);
			outInfo.Name = data.name;
			outInfo.TypeIndex = typeIndex;
			outInfo.Flags = FunctionMemberFlags::None;
			// Initialize with default values to prevent nullptr marshaling
			outInfo.ReturnType = StringBuffers::AllocateString("");
			outInfo.Parameters = StringBuffers::AllocateString("");

			// Extract function signature
			auto methodRecord = PDB->TypeTablePtr->GetTypeRecord(typeIndex);
			if (methodRecord)
			{
				std::string returnType, parameters;
				if (SignatureHelpers::GetMethodSignature(*PDB->TypeTablePtr, methodRecord, returnType, parameters))
				{
					outInfo.ReturnType = StringBuffers::AllocateString(returnType);
					outInfo.Parameters = StringBuffers::AllocateString(parameters);
				}

				// Check if method is const by looking at the thistype modifier
				if (methodRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_MFUNCTION)
				{
					uint32_t thisTypeIndex = methodRecord->data.LF_MFUNCTION.thistype;
					auto thisTypeRecord = PDB->TypeTablePtr->GetTypeRecord(thisTypeIndex);

					if (thisTypeRecord)
					{
						// For member functions, thistype is a pointer to the class
						// For const member functions, it's a pointer to a const-modified class
						if (thisTypeRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_POINTER)
						{
							uint32_t pointedToIndex = thisTypeRecord->data.LF_POINTER.utype;
							auto pointedToRecord = PDB->TypeTablePtr->GetTypeRecord(pointedToIndex);

							if (pointedToRecord && pointedToRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_MODIFIER)
							{
								if (pointedToRecord->data.LF_MODIFIER.attr.MOD_const)
								{
									outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Const;
								}
							}
						}
						// Fallback: direct modifier (rare)
						else if (thisTypeRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_MODIFIER)
						{
							if (thisTypeRecord->data.LF_MODIFIER.attr.MOD_const)
							{
								outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Const;
							}
						}
					}
				}

			}

			// Set function flags based on method property
			if (methodProp == MethodProperty::Static)
			{
				outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Static;
			}
			else
			{
				// Check if method is virtual (Virtual, Intro, PureVirt, or PureIntro)
				if (methodProp == MethodProperty::Virtual ||
				    methodProp == MethodProperty::Intro ||
				    methodProp == MethodProperty::PureVirt ||
				    methodProp == MethodProperty::PureIntro)
				{
					outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Virtual;
				}

				if (methodProp == MethodProperty::PureVirt || methodProp == MethodProperty::PureIntro)
					outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Pure;

				if (methodProp == MethodProperty::Intro || methodProp == MethodProperty::PureIntro)
					outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Intro;
			}

			// Check if we need to include vbaseoff field
			if (methodProp == MethodProperty::Intro || methodProp == MethodProperty::PureIntro)
				entrySize += sizeof(uint32_t);

			offsetInMethodList += entrySize;
		}
	}

	void Visit(const PDB::CodeView::TPI::FieldList* Entry, const LF_ONEMETHOD& data)
	{
		using PDB::CodeView::TPI::MethodProperty;

		FFunctionMemberInfo& outInfo = *(FunctionInfos++);

		const uint8_t* addr = reinterpret_cast<const uint8_t*>(&data.vbaseoff);

		// Skip vbaseoff if intro or pureintro
		MethodProperty mprop = static_cast<MethodProperty>(data.attributes.mprop);
		if (mprop == MethodProperty::Intro || mprop == MethodProperty::PureIntro)
		{
			addr += sizeof(uint32_t);
		}

		outInfo.Name = reinterpret_cast<const char*>(addr);
		outInfo.TypeIndex = data.index;
		outInfo.Flags = FunctionMemberFlags::None;
		// Initialize with default values to prevent nullptr marshaling
		outInfo.ReturnType = StringBuffers::AllocateString("");
		outInfo.Parameters = StringBuffers::AllocateString("");

		// Extract function signature
		auto methodRecord = PDB->TypeTablePtr->GetTypeRecord(data.index);
		if (methodRecord)
		{
			std::string returnType, parameters;
			if (SignatureHelpers::GetMethodSignature(*PDB->TypeTablePtr, methodRecord, returnType, parameters))
			{
				outInfo.ReturnType = StringBuffers::AllocateString(returnType);
				outInfo.Parameters = StringBuffers::AllocateString(parameters);
			}

			// Check if method is const by looking at the thistype modifier
			if (methodRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_MFUNCTION)
			{
				uint32_t thisTypeIndex = methodRecord->data.LF_MFUNCTION.thistype;
				auto thisTypeRecord = PDB->TypeTablePtr->GetTypeRecord(thisTypeIndex);
				
				if (thisTypeRecord)
				{
					// For member functions, thistype is a pointer to the class
					// For const member functions, it's a pointer to a const-modified class
					if (thisTypeRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_POINTER)
					{
						uint32_t pointedToIndex = thisTypeRecord->data.LF_POINTER.utype;
						auto pointedToRecord = PDB->TypeTablePtr->GetTypeRecord(pointedToIndex);
						
						if (pointedToRecord && pointedToRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_MODIFIER)
						{
							if (pointedToRecord->data.LF_MODIFIER.attr.MOD_const)
							{
								outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Const;
							}
						}
					}
					// Fallback: direct modifier (rare)
					else if (thisTypeRecord->header.kind == PDB::CodeView::TPI::TypeRecordKind::LF_MODIFIER)
					{
						if (thisTypeRecord->data.LF_MODIFIER.attr.MOD_const)
						{
							outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Const;
						}
					}
				}
			}
		}

		if (data.attributes.pseudo == 0)
		{
			if (mprop == MethodProperty::Static)
			{
				outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Static;
			}
			else
			{
				// Check if method is virtual (Virtual, Intro, PureVirt, or PureIntro)
				if (mprop == MethodProperty::Virtual ||
				    mprop == MethodProperty::Intro ||
				    mprop == MethodProperty::PureVirt ||
				    mprop == MethodProperty::PureIntro)
				{
					outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Virtual;
				}

				if (mprop == MethodProperty::PureVirt || mprop == MethodProperty::PureIntro)
					outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Pure;

				if (mprop == MethodProperty::Intro || mprop == MethodProperty::PureIntro)
					outInfo.Flags = outInfo.Flags | FunctionMemberFlags::Intro;
			}
		}
	}

	PDBHandle* PDB;
	FFunctionMemberInfo* FunctionInfos;

	FReadFunctionMemberOperations(PDBHandle* pdbHandle, FFunctionMemberInfo* inOutFunctionInfos)
	: PDB(pdbHandle)
	, FunctionInfos(inOutFunctionInfos)
	{
	}
};

extern "C" PDBREADER_API void ReadFunctionMembers(
	PDBHandle* handle,
	const void* fieldListRecord,
	FFunctionMemberInfo* outFunctions
	)
{
	// Clear string buffer from previous batch
	// Safe because C# has already marshaled previous strings to managed copies
	StringBuffers::ClearStrings();

	const PDB::CodeView::TPI::Record* record = reinterpret_cast<const PDB::CodeView::TPI::Record*>(fieldListRecord);
	FReadFunctionMemberOperations op(handle, outFunctions);
	WalkFieldList(handle, record, op);
}

// Parses an MSVC-decorated name and builds a fully qualified key "Outer::Inner::FuncName".
// Handles regular methods (?funcName@class@ns@@...), constructors (??0class@ns@@...),
// and destructors (??1class@ns@@...).
// Returns false if the name cannot be parsed or is not a member function.
static bool ParseDecoratedName(const char* name, std::string& outKey)
{
	if (!name || name[0] != '?')
		return false;

	std::string funcName;
	bool isConstructor = false;
	bool isDestructor = false;
	const char* p = name;

	if (p[1] == '?')
	{
		// Special name: ??0 = constructor, ??1 = destructor, others = skip
		if (p[2] == '0')
			isConstructor = true;
		else if (p[2] == '1')
			isDestructor = true;
		else
			return false;
		p += 3; // skip ??0 / ??1
	}
	else
	{
		// Regular method: ?funcName@...
		p += 1; // skip leading '?'
		const char* funcEnd = strchr(p, '@');
		if (!funcEnd)
			return false;
		funcName.assign(p, funcEnd - p);
		p = funcEnd + 1;
	}

	// Parse scope segments: inner@outer@...@@ (double @ terminates)
	std::vector<std::string> segments;
	while (*p != '\0')
	{
		if (*p == '@')
			break; // double @@ = end of scope
		const char* segEnd = strchr(p, '@');
		if (!segEnd)
			break;
		segments.emplace_back(p, segEnd - p);
		p = segEnd + 1;
	}

	if (segments.empty())
		return false;

	// For constructors/destructors the immediate class name is segments[0]
	if (isConstructor)
		funcName = segments[0];
	else if (isDestructor)
		funcName = "~" + segments[0];

	// Build "outermost::...::innermost::funcName"
	outKey.clear();
	for (int i = (int)segments.size() - 1; i >= 0; --i)
	{
		if (!outKey.empty()) outKey += "::";
		outKey += segments[i];
	}
	outKey += "::";
	outKey += funcName;
	return true;
}

// Iterates all DBI module symbol + line streams and the public symbol stream to build
// a map from "FullClassName::FunctionName" to the source file and first line number.
// Uses a two-pass approach to handle LTCG builds where the linker module contains
// S_LPROC32 symbols but has no C13 line info (c13Size == 0).
// Call this once before querying GetFunctionSourceLocation.
extern "C" PDBREADER_API void BuildFunctionSourceLocations(PDBHandle* handle)
{
	const PDB::InfoStream infoStream(handle->RawFile);
	if (!infoStream.HasNamesStream())
		return;

	const PDB::NamesStream namesStream = infoStream.CreateNamesStream(handle->RawFile);
	const PDB::DBIStream dbiStream = PDB::CreateDBIStream(handle->RawFile);
	const PDB::ModuleInfoStream moduleInfoStream = dbiStream.CreateModuleInfoStream(handle->RawFile);
	const PDB::ArrayView<PDB::ModuleInfoStream::Module> modules = moduleInfoStream.GetModules();
	const PDB::CoalescedMSFStream symbolRecordStream = dbiStream.CreateSymbolRecordStream(handle->RawFile);

	// Fully-resolved line info stored in the global map (avoids dangling pointers into
	// per-module stream memory after the module loop ends).
	struct ResolvedLineInfo { std::string filename; uint32_t line; };
	std::unordered_map<uint64_t, ResolvedLineInfo> addrToLine;

	// Pass 1: build a global addrToLine from ALL modules that have C13 line info.
	// Deliberately does NOT require HasSymbolStream() so that .obj modules whose
	// S_LPROC32 records were merged into the linker module still contribute line data.
	for (const PDB::ModuleInfoStream::Module& module : modules)
	{
		if (!module.HasLineStream())
			continue;

		const PDB::ModuleLineStream lineStream = module.CreateLineStream(handle->RawFile);

		// Collect pending entries first; S_FILECHECKSUMS may appear before or after S_LINES.
		struct PendingLine { uint64_t addrKey; uint32_t fileChecksumOffset; uint32_t lineNum; };
		std::vector<PendingLine> pending;
		const PDB::CodeView::DBI::FileChecksumHeader* checksumBase = nullptr;

		lineStream.ForEachSection([&](const PDB::CodeView::DBI::LineSection* section)
		{
			if (section->header.kind == PDB::CodeView::DBI::DebugSubsectionKind::S_LINES)
			{
				lineStream.ForEachLinesBlock(section,
					[&](const PDB::CodeView::DBI::LinesFileBlockHeader* blockHeader,
					    const PDB::CodeView::DBI::Line* lines,
					    const PDB::CodeView::DBI::Column*)
					{
						if (blockHeader->numLines == 0) return;
						uint64_t key = ((uint64_t)section->linesHeader.sectionIndex << 32)
						             | (uint64_t)section->linesHeader.sectionOffset;
						pending.push_back({key, blockHeader->fileChecksumOffset, lines[0].linenumStart});
					});
			}
			else if (section->header.kind == PDB::CodeView::DBI::DebugSubsectionKind::S_FILECHECKSUMS)
			{
				checksumBase = &section->checksumHeader;
			}
		});

		if (!checksumBase)
			continue;

		for (const PendingLine& p : pending)
		{
			if (addrToLine.count(p.addrKey))
				continue; // first occurrence wins

			const PDB::CodeView::DBI::FileChecksumHeader* checksumHeader =
				PDB::Pointer::Offset<const PDB::CodeView::DBI::FileChecksumHeader*>(
					checksumBase, p.fileChecksumOffset);
			const char* filename = namesStream.GetFilename(checksumHeader->filenameOffset);
			if (!filename)
				continue;

			addrToLine.emplace(p.addrKey, ResolvedLineInfo{std::string(filename), p.lineNum});
		}
	}

	// Helper: parse decorated name, look up address in addrToLine, store result.
	auto tryStore = [&](const char* decoratedName, uint16_t section, uint32_t offset)
	{
		std::string key;
		if (!ParseDecoratedName(decoratedName, key))
			return;
		if (handle->FunctionSourceLocations.count(key))
			return; // first occurrence wins

		uint64_t addrKey = ((uint64_t)section << 32) | (uint64_t)offset;
		auto lineIt = addrToLine.find(addrKey);
		if (lineIt == addrToLine.end())
			return;

		handle->FunctionSourceLocations.emplace(
			key, FSourceLocation{lineIt->second.filename, lineIt->second.line});
	};

	// Pass 2a: function symbols from per-module symbol streams.
	for (const PDB::ModuleInfoStream::Module& module : modules)
	{
		if (!module.HasSymbolStream())
			continue;

		const PDB::ModuleSymbolStream symbolStream = module.CreateSymbolStream(handle->RawFile);
		symbolStream.ForEachSymbol([&](const PDB::CodeView::DBI::Record* record)
		{
			using Kind = PDB::CodeView::DBI::SymbolRecordKind;
			if (record->header.kind == Kind::S_LPROC32)
				tryStore(record->data.S_LPROC32.name, record->data.S_LPROC32.section, record->data.S_LPROC32.offset);
			else if (record->header.kind == Kind::S_GPROC32)
				tryStore(record->data.S_GPROC32.name, record->data.S_GPROC32.section, record->data.S_GPROC32.offset);
			else if (record->header.kind == Kind::S_LPROC32_ID)
				tryStore(record->data.S_LPROC32_ID.name, record->data.S_LPROC32_ID.section, record->data.S_LPROC32_ID.offset);
			else if (record->header.kind == Kind::S_GPROC32_ID)
				tryStore(record->data.S_GPROC32_ID.name, record->data.S_GPROC32_ID.section, record->data.S_GPROC32_ID.offset);
		});
	}

	// Pass 2b: function symbols from the public symbol stream.
	// LTCG builds consolidate many S_LPROC32 records into the linker module which has
	// no C13 line stream, so Pass 2a alone misses them. Public symbols cover this gap.
	const PDB::PublicSymbolStream publicStream = dbiStream.CreatePublicSymbolStream(handle->RawFile);
	const PDB::ArrayView<PDB::HashRecord> hashRecords = publicStream.GetRecords();
	for (const PDB::HashRecord& hashRecord : hashRecords)
	{
		const PDB::CodeView::DBI::Record* record = publicStream.GetRecord(symbolRecordStream, hashRecord);
		if (record->header.kind != PDB::CodeView::DBI::SymbolRecordKind::S_PUB32)
			continue;
		if ((PDB_AS_UNDERLYING(record->data.S_PUB32.flags) &
		     PDB_AS_UNDERLYING(PDB::CodeView::DBI::PublicSymbolFlags::Function)) == 0u)
			continue;

		tryStore(record->data.S_PUB32.name,
		         record->data.S_PUB32.section,
		         record->data.S_PUB32.offset);
	}
}

// Looks up the source location for the given fully-qualified class name + function name.
// Returns true and fills *outFile / *outLine on success.
// *outFile points into a string stored in the handle and is valid for the handle's lifetime.
extern "C" PDBREADER_API bool GetFunctionSourceLocation(
	PDBHandle*   handle,
	const char*  className,
	const char*  functionName,
	const char** outFile,
	uint32_t*    outLine)
{
	std::string key = std::string(className) + "::" + functionName;
	auto it = handle->FunctionSourceLocations.find(key);
	if (it == handle->FunctionSourceLocations.end())
		return false;

	*outFile = it->second.File.c_str();
	*outLine = it->second.Line;
	return true;
}

// Reads the IPI stream to build a map from fully-qualified UDT name to the source file
// and line where that UDT (class/struct/union) is declared.
// LF_UDT_SRC_LINE  - compiler-generated; stringIndex is an IPI type index for LF_STRING_ID.
// LF_UDT_MOD_SRC_LINE - linker-generated (LTCG); stringIndex is an offset into the /names stream.
// Call this once before querying GetTypeSourceLocation.
extern "C" PDBREADER_API void BuildTypeSourceLocations(PDBHandle* handle)
{
	if (PDB::HasValidIPIStream(handle->RawFile) != PDB::ErrorCode::Success)
		return;

	const PDB::IPIStream ipiStream = PDB::CreateIPIStream(handle->RawFile);
	const PDB::ArrayView<const PDB::CodeView::IPI::Record*> ipiRecords = ipiStream.GetTypeRecords();
	const uint32_t ipiBegin = ipiStream.GetFirstTypeIndex();

	const PDB::InfoStream infoStream(handle->RawFile);
	if (!infoStream.HasNamesStream())
		return;
	const PDB::NamesStream namesStream = infoStream.CreateNamesStream(handle->RawFile);

	using IpiKind = PDB::CodeView::IPI::TypeRecordKind;
	using TpiKind = PDB::CodeView::TPI::TypeRecordKind;

	for (size_t i = 0; i < ipiRecords.GetLength(); ++i)
	{
		const PDB::CodeView::IPI::Record* ipiRecord = ipiRecords[i];

		const char* filename = nullptr;
		uint32_t typeIndex = 0;
		uint32_t line = 0;

		if (ipiRecord->header.kind == IpiKind::LF_UDT_SRC_LINE)
		{
			typeIndex = ipiRecord->data.LF_UDT_SRC_LINE.typeIndex;
			line = ipiRecord->data.LF_UDT_SRC_LINE.line;

			// stringIndex is an IPI type index pointing to a LF_STRING_ID record
			const uint32_t stringIndex = ipiRecord->data.LF_UDT_SRC_LINE.stringIndex;
			if (stringIndex < ipiBegin || stringIndex >= ipiBegin + (uint32_t)ipiRecords.GetLength())
				continue;
			const PDB::CodeView::IPI::Record* stringRecord = ipiRecords[stringIndex - ipiBegin];
			if (stringRecord->header.kind != IpiKind::LF_STRING_ID)
				continue;
			filename = stringRecord->data.LF_STRING_ID.name;
		}
		else if (ipiRecord->header.kind == IpiKind::LF_UDT_MOD_SRC_LINE)
		{
			typeIndex = ipiRecord->data.LF_UDT_MOD_SRC_LINE.typeIndex;
			line = ipiRecord->data.LF_UDT_MOD_SRC_LINE.line;

			// stringIndex is a byte offset into the /names stream
			filename = namesStream.GetFilename(ipiRecord->data.LF_UDT_MOD_SRC_LINE.stringIndex);
		}
		else
		{
			continue;
		}

		if (!filename || *filename == '\0' || line == 0)
			continue;

		// Resolve the UDT name from the TPI stream
		const PDB::CodeView::TPI::Record* typeRecord = handle->TypeTablePtr->GetTypeRecord(typeIndex);
		if (!typeRecord)
			continue;

		const char* typeName = nullptr;
		if (typeRecord->header.kind == TpiKind::LF_CLASS || typeRecord->header.kind == TpiKind::LF_STRUCTURE)
		{
			if (typeRecord->data.LF_CLASS.property.fwdref)
				continue; // skip forward declarations
			typeName = GetLeafName(typeRecord->data.LF_CLASS.data, typeRecord->data.LF_CLASS.lfEasy.kind);
		}
		else if (typeRecord->header.kind == TpiKind::LF_UNION)
		{
			typeName = GetLeafName(typeRecord->data.LF_UNION.data, static_cast<TpiKind>(0));
		}
		else
		{
			continue;
		}

		if (!typeName || *typeName == '\0')
			continue;

		// First occurrence wins (compiler record before linker record in iteration order)
		handle->TypeSourceLocations.emplace(
			std::string(typeName), FSourceLocation{std::string(filename), line});
	}
}

// Looks up the source file and line where the given UDT (class/struct/union) is declared.
// Returns true and fills *outFile / *outLine on success.
// *outFile points into a string stored in the handle and is valid for the handle's lifetime.
extern "C" PDBREADER_API bool GetTypeSourceLocation(
	PDBHandle*   handle,
	const char*  typeName,
	const char** outFile,
	uint32_t*    outLine)
{
	auto it = handle->TypeSourceLocations.find(typeName);
	if (it == handle->TypeSourceLocations.end())
		return false;

	*outFile = it->second.File.c_str();
	*outLine = it->second.Line;
	return true;
}
