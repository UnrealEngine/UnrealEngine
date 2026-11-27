// Copyright Epic Games, Inc. All Rights Reserved.

#include "VectorVMCbufferLayout.h"

#include "Misc/Char.h"
#include "ShaderPreprocessTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogVVMCbufferLayout, Log, All);

// ---------------------------------------------------------------------------
// BuildCbufferLayout
// ---------------------------------------------------------------------------

FCbufferLayoutResult BuildCbufferLayout(
	TArray<FCbufferVarInfo>&              InOutVars,
	const TArray<TPair<FString, uint32>>* DeclaredCbufferLayout,
	const TMap<FString, uint32>*          DeclaredMemberCStructOffsets)
{
	FCbufferLayoutResult Result;

	// Collect pointers to top-level cbuffer vars (VarId != 0) and sort by VarId for a deterministic, stable layout
	// across compilations.
	TArray<FCbufferVarInfo*> CbufferVars;
	for (FCbufferVarInfo& V : InOutVars)
	{
		if (V.VarId != 0)
		{
			CbufferVars.Add(&V);
		}
	}
	CbufferVars.Sort(
		[](const FCbufferVarInfo& A, const FCbufferVarInfo& B)
		{
			return A.VarId < B.VarId;
		}
	);

	if (DeclaredCbufferLayout && DeclaredCbufferLayout->Num() > 0)
	{
		// Build name -> base-offset map from the HLSL declaration order. This includes cbuffers DXC pruned entirely
		// (unused ones), so all surviving SPIR-V variables receive the correct base offset relative to the engine's
		// runtime constant buffer layout.
		TMap<FString, uint32> NameToBase;
		uint32 RunningOffset = 0;
		for (const TPair<FString, uint32>& Entry : *DeclaredCbufferLayout)
		{
			NameToBase.Add(Entry.Key, RunningOffset);
			RunningOffset += Entry.Value;
		}
		Result.TotalSizeBytes = RunningOffset;

		for (FCbufferVarInfo* V : CbufferVars)
		{
			if (const uint32* Base = NameToBase.Find(V->StructName))
			{
				Result.UniformVarBaseOffsets.Add(V->VarId, *Base);
			}
			else
			{
				// Typically a global declared outside any cbuffer block ($Globals). Its runtime location is unknown,
				// and placing it at the end of the cbuffer data would alias the literal table.
				Result.Error = FString::Printf(TEXT("Uniform block '%s' is not a declared cbuffer; VectorVM parameters must be declared inside a cbuffer"), *V->StructName);
				return Result;
			}
		}
	}
	else if (!CbufferVars.IsEmpty())
	{
		Result.Error = FString::Printf(TEXT("Uniform block '%s' is used but no cbuffer declarations were found"), *CbufferVars[0]->StructName);
		return Result;
	}
	else
	{
		// Fallback: sequential layout from only the SPIR-V-present cbuffer variables, using the high-water mark of
		// accessed struct members as each one's size.
		uint32 RunningOffset = 0;
		for (FCbufferVarInfo* V : CbufferVars)
		{
			Result.UniformVarBaseOffsets.Add(V->VarId, RunningOffset);

			uint32 CbufEndByte = 0;
			for (const FCbufferMemberInfo& M : V->Members)
			{
				CbufEndByte = FMath::Max(CbufEndByte, M.ByteOffset + M.SizeBytes);
			}
			CbufEndByte = (CbufEndByte + 3u) & ~3u;
			RunningOffset += CbufEndByte;
		}
		Result.TotalSizeBytes = RunningOffset;
	}

	// Override D3D-packed member offsets with C-struct offsets. DXC generates SPIR-V OpMemberDecorate Offset values
	// following D3D cbuffer packing rules (e.g. float3 padded to float4 alignment within a row). The VectorVM runtime
	// and HLSLcc use plain C-struct sequential packing (4-byte aligned, no straddle rule). Apply overrides to all
	// entries - both top-level cbuffer structs and nested user-defined struct types.
	if (DeclaredMemberCStructOffsets)
	{
		for (FCbufferVarInfo& V : InOutVars)
		{
			for (FCbufferMemberInfo& M : V.Members)
			{
				const FString Key = V.StructName + TEXT("::") + M.Name;
				if (const uint32* Override = DeclaredMemberCStructOffsets->Find(Key))
				{
					M.ByteOffset = *Override;
				}
			}
		}
	}

	return Result;
}

// ---------------------------------------------------------------------------
// ExtractCbufferDeclaredLayoutFromHlsl
// ---------------------------------------------------------------------------

TArray<TPair<FString, uint32>> ExtractCbufferDeclaredLayoutFromHlsl(
	const FShaderPreprocessOutput& PreprocessOutput,
	TMap<FString, uint32>&         OutMemberCStructOffsets,
	FString&                       OutError)
// OutMemberCStructOffsets receives (CbufferName::MemberName -> C-struct byte offset) entries.
{
	TArray<TPair<FString, uint32>> Result;
	OutMemberCStructOffsets.Reset();
	OutError.Reset();

	const FAnsiStringView AnsiSource = PreprocessOutput.GetSourceViewAnsi();
	TArray<ANSICHAR> NullTerminated;
	NullTerminated.Append(AnsiSource.GetData(), AnsiSource.Len());
	NullTerminated.Add('\0');
	const FString Src(ANSI_TO_TCHAR(NullTerminated.GetData()));

	const TCHAR* p   = *Src;
	const TCHAR* End = p + Src.Len();

	// ---- low-level helpers ------------------------------------------------

	auto SkipWS = [&]()
	{
		while (p < End)
		{
			if (FChar::IsWhitespace(*p))
			{
				++p;
			}
			else if (p + 1 < End && p[0] == '/' && p[1] == '*')
			{
				// Block comment (includes /*N*/ preprocessor line annotations).
				p += 2;
				while (p + 1 < End && !(p[0] == '*' && p[1] == '/'))
				{
					++p;
				}
				if (p + 1 < End)
				{
					p += 2;
				}
			}
			else if (p + 1 < End && p[0] == '/' && p[1] == '/')
			{
				// Line comment.
				while (p < End && *p != '\n')
				{
					++p;
				}
			}
			else
			{
				break;
			}
		}
	};

	auto ReadIdent = [&]() -> FString
	{
		SkipWS();
		if (p >= End || (!FChar::IsAlpha(*p) && *p != '_'))
		{
			return {};
		}
		const TCHAR* Start = p;
		while (p < End && (FChar::IsAlpha(*p) || FChar::IsDigit(*p) || *p == '_'))
		{
			++p;
		}
		return FString::ConstructFromPtrSize(Start, int32(p - Start));
	};

	auto ReadUInt = [&]() -> uint32
	{
		SkipWS();
		if (p >= End || !FChar::IsDigit(*p))
		{
			return 0u;
		}
		const TCHAR* Start = p;
		while (p < End && FChar::IsDigit(*p))
		{
			++p;
		}
		return (uint32)FCString::Strtoui64(Start, nullptr, 10);
	};

	// Advance past the next occurrence of Ch, consuming it.
	auto SkipPast = [&](TCHAR Ch)
	{
		while (p < End && *p != Ch)
		{
			++p;
		}
		if (p < End)
		{
			++p;
		}
	};

	// Parses what follows a member name: an optional single "[N]" with a positive decimal N, then ';' or a ':'
	// annotation. Generic types, multiple declarators and multi-dimensional or non-literal array sizes would otherwise
	// be laid out as a single element, so they are rejected instead of guessed at.
	auto ParseMemberTail = [&](uint32& OutArrayCount) -> bool
	{
		OutArrayCount = 1;
		SkipWS();
		if (p < End && *p == '[')
		{
			++p; // consume '['
			const uint32 N = ReadUInt();
			SkipWS();
			if (N == 0 || p >= End || *p != ']')
			{
				return false;
			}
			++p; // consume ']'
			OutArrayCount = N;
			SkipWS();
		}
		if (p >= End || (*p != ';' && *p != ':'))
		{
			return false;
		}
		// Skip to ';' (handles packoffset / semantic annotations, if any).
		SkipPast(TEXT(';'));
		return true;
	};

	auto FailParse = [&](FString&& Message)
	{
		OutError = MoveTemp(Message);
		Result.Reset();
		OutMemberCStructOffsets.Reset();
	};

	// ---- HLSL type-size table ---------------------------------------------
	// Returns the size of one element in bytes using HLSLcc's simple sequential packing: Rows x Cols x 4 bytes (no
	// per-row 16-byte padding, no straddle rule). This matches the C-struct layout HLSLcc uses internally.
	auto LookupTypeSize = [](const FString& TypeName) -> uint32
	{
		// Matrices: Rows * Cols * 4.
		static const struct
		{
			const TCHAR* Name;
			uint32 Floats;
		} MatTable[] = {
			{TEXT("float4x4"),  16},
			{TEXT("float4x3"),  12},
			{TEXT("float4x2"),  8 },
			{TEXT("float4x1"),  4 },
			{TEXT("float3x4"),  12},
			{TEXT("float3x3"),  9 },
			{TEXT("float3x2"),  6 },
			{TEXT("float3x1"),  3 },
			{TEXT("float2x4"),  8 },
			{TEXT("float2x3"),  6 },
			{TEXT("float2x2"),  4 },
			{TEXT("float2x1"),  2 },
			{TEXT("float1x4"),  4 },
			{TEXT("float1x3"),  3 },
			{TEXT("float1x2"),  2 },
			{TEXT("float1x1"),  1 },
			{TEXT("int4x4"),    16},
			{TEXT("int3x3"),    9 },
			{TEXT("int2x2"),    4 },
			{TEXT("uint4x4"),   16},
			{TEXT("uint3x3"),   9 },
			{TEXT("uint2x2"),   4 },
		};
		for (const auto& M : MatTable)
		{
			if (TypeName == M.Name)
			{
				return M.Floats * 4u;
			}
		}

		// Scalars and vectors.
		static const struct
		{
			const TCHAR* Name;
			uint32 Size;
		} ScalarTable[] = {
			{TEXT("float4"),  16},
			{TEXT("float3"),  12},
			{TEXT("float2"),  8 },
			{TEXT("float1"),  4 },
			{TEXT("float"),   4 },
			{TEXT("int4"),    16},
			{TEXT("int3"),    12},
			{TEXT("int2"),    8 },
			{TEXT("int1"),    4 },
			{TEXT("int"),     4 },
			{TEXT("uint4"),   16},
			{TEXT("uint3"),   12},
			{TEXT("uint2"),   8 },
			{TEXT("uint1"),   4 },
			{TEXT("uint"),    4 },
			{TEXT("bool4"),   16},
			{TEXT("bool3"),   12},
			{TEXT("bool2"),   8 },
			{TEXT("bool1"),   4 },
			{TEXT("bool"),    4 },
			{TEXT("double"),  8 },
			{TEXT("dword"),   4 },
		};
		// No half types: Platform.ush defines half as float before this text is parsed, and an unknown type is reported
		// as an error rather than guessed.
		for (const auto& S : ScalarTable)
		{
			if (TypeName == S.Name)
			{
				return S.Size;
			}
		}

		return 0u; // unknown type
	};

	// ---- Main scan --------------------------------------------------------

	// User-defined struct sizes (name -> size in bytes using C-struct packing). Populated on the fly as struct
	// definitions are encountered; used as a fallback in LookupTypeSize for cbuffer members of user-defined types (e.g.
	// a struct holding a float3 and an int). HLSL requires a struct to be declared before it is used, so a single
	// forward pass is sufficient.
	TMap<FString, uint32> UserStructSizes;

	// Structs whose member declarations could not be parsed (name -> error). Every struct in the source is scanned, and
	// most never appear in a cbuffer (some contain methods), so the error is only reported if a cbuffer uses the struct.
	TMap<FString, FString> MalformedStructErrors;

	// Extended type-size lookup that includes user-defined structs.
	auto LookupTypeSizeExtended = [&](const FString& TypeName) -> uint32
	{
		if (const uint32 Sz = LookupTypeSize(TypeName))
		{
			return Sz;
		}
		if (const uint32* Sz = UserStructSizes.Find(TypeName))
		{
			return *Sz;
		}
		return 0u;
	};

	while (p < End)
	{
		const FString Kw = ReadIdent();
		if (Kw.IsEmpty())
		{
			if (p < End)
			{
				++p;
			}
			continue;
		}

		if (Kw == TEXT("struct"))
		{
			// Collect the struct's size so we can use it when it appears as a cbuffer member type.
			const FString StructName = ReadIdent();
			if (StructName.IsEmpty())
			{
				continue;
			}

			// Skip to '{'.
			while (p < End && *p != '{' && *p != ';')
			{
				++p;
			}
			if (p >= End || *p == ';')
			{
				continue;
			}
			++p; // consume '{'

			uint32 StructOffset = 0;
			bool bStructSizeKnown = true;
			while (p < End)
			{
				SkipWS();
				if (p >= End)
				{
					break;
				}
				if (*p == '}')
				{
					++p;
					break;
				}

				FString TypeName = ReadIdent();
				if (TypeName.IsEmpty())
				{
					if (p < End)
					{
						++p;
					}
					continue;
				}

				// Skip qualifiers (same set as cbuffer member parsing).
				static const TCHAR* const SQualifiers[] = {
					TEXT("row_major"), TEXT("column_major"), TEXT("const"),
					TEXT("static"), TEXT("uniform"), TEXT("precise"), TEXT("nointerpolation"),
				};
				bool bWasQualifier = true;
				while (bWasQualifier)
				{
					bWasQualifier = false;
					for (const TCHAR* Q : SQualifiers)
					{
						if (TypeName == Q)
						{
							TypeName      = ReadIdent();
							bWasQualifier = true;
							break;
						}
					}
				}

				const FString MemberName = ReadIdent();
				if (MemberName.IsEmpty())
				{
					MalformedStructErrors.FindOrAdd(StructName, FString::Printf(TEXT("struct %s: expected a member name after type '%s'"), *StructName, *TypeName));
					bStructSizeKnown = false;
					SkipPast(TEXT(';'));
					continue;
				}

				uint32 ArrayCount = 1;
				if (!ParseMemberTail(ArrayCount))
				{
					MalformedStructErrors.FindOrAdd(StructName, FString::Printf(TEXT("struct %s: unsupported declaration of member '%s'; expected 'Type Name;' or 'Type Name[N];' with a positive decimal N"), *StructName, *MemberName));
					bStructSizeKnown = false;
					SkipPast(TEXT(';'));
					continue;
				}

				const uint32 ElemSize = LookupTypeSizeExtended(TypeName);
				if (ElemSize == 0)
				{
					bStructSizeKnown = false;
					continue;
				}

				StructOffset = (StructOffset + 3u) & ~3u;

				// Record member C-struct offsets for this struct type so the translator can override DXC's D3D member
				// offsets when needed.
				OutMemberCStructOffsets.Add(StructName + TEXT("::") + MemberName, StructOffset);

				StructOffset += ArrayCount * ElemSize;
			}

			if (StructOffset > 0 && bStructSizeKnown)
			{
				UserStructSizes.Add(StructName, StructOffset);
			}

			continue;
		}

		if (Kw != TEXT("cbuffer"))
		{
			continue;
		}

		const FString CbufName = ReadIdent();
		if (CbufName.IsEmpty())
		{
			continue;
		}

		// Skip optional `: register(bN)` annotation, then advance to `{`.
		while (p < End && *p != '{')
		{
			++p;
		}
		if (p >= End)
		{
			break;
		}
		++p; // consume '{'

		// --- Parse member declarations until matching `}` ---
		uint32 Offset = 0;

		while (p < End)
		{
			SkipWS();
			if (p >= End)
			{
				break;
			}

			if (*p == '}')
			{
				++p;
				break;
			}

			// Read type name, skipping any HLSL qualifiers that precede it.
			FString TypeName = ReadIdent();
			if (TypeName.IsEmpty())
			{
				if (p < End)
				{
					++p;
				}
				continue;
			}

			static const TCHAR* const Qualifiers[] = {
				TEXT("row_major"), TEXT("column_major"), TEXT("const"),
				TEXT("static"), TEXT("uniform"), TEXT("precise"), TEXT("nointerpolation"),
			};
			bool bWasQualifier = true;
			while (bWasQualifier)
			{
				bWasQualifier = false;
				for (const TCHAR* Q : Qualifiers)
				{
					if (TypeName == Q)
					{
						TypeName      = ReadIdent();
						bWasQualifier = true;
						break;
					}
				}
			}

			// Read member name.
			const FString MemberName = ReadIdent();
			if (MemberName.IsEmpty())
			{
				FailParse(FString::Printf(TEXT("cbuffer %s: expected a member name after type '%s'"), *CbufName, *TypeName));
				return Result;
			}

			uint32 ArrayCount = 1;
			if (!ParseMemberTail(ArrayCount))
			{
				FailParse(FString::Printf(TEXT("cbuffer %s: unsupported declaration of member '%s'; expected 'Type Name;' or 'Type Name[N];' with a positive decimal N"), *CbufName, *MemberName));
				return Result;
			}

			if (const FString* StructError = MalformedStructErrors.Find(TypeName))
			{
				FailParse(FString::Printf(TEXT("cbuffer %s: member '%s': %s"), *CbufName, *MemberName, **StructError));
				return Result;
			}

			// Advance Offset: HLSLcc uses simple sequential C-struct packing - no straddle rule, no per-row matrix
			// padding. Members are laid out at 4-byte-aligned offsets with ElemSize = Rows*Cols*4 bytes.
			// LookupTypeSizeExtended also handles user-defined struct types (e.g. LWCUserParamStruct_SWC) whose sizes
			// are collected above.
			const uint32 ElemSize = LookupTypeSizeExtended(TypeName);
			if (ElemSize == 0)
			{
				FailParse(FString::Printf(TEXT("cbuffer %s: cannot determine the size of member '%s' of type '%s'"), *CbufName, *MemberName, *TypeName));
				return Result;
			}

			Offset = (Offset + 3u) & ~3u; // 4-byte align (already satisfied for all standard types)

			// Record the C-struct offset of this member so the translator can override the D3D-packed offsets that DXC
			// baked into the SPIR-V.
			OutMemberCStructOffsets.Add(CbufName + TEXT("::") + MemberName, Offset);

			Offset += ArrayCount * ElemSize;
		}

		// No padding - use the raw final offset as the declared size.
		const uint32 TotalSize = Offset;
		if (TotalSize > 0)
		{
			Result.Add(TPair<FString, uint32>(CbufName, TotalSize));
		}
	}

	return Result;
}
