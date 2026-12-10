// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// VectorVMSemanticDiff - per-channel expression-tree comparison between
// HLSLcc and DXC VVM compiler outputs.
//
// We use a single forward pass over the op list.  For each register we
// maintain a 64-bit content hash of its current definition expression.
// Hashes are combined structurally (commutative ops sort child hashes first)
// so two semantically identical sub-expressions always produce the same hash
// regardless of register assignments.  This is O(N), uses bounded memory,
// and avoids the exponential string explosion caused by squaring patterns
// such as  R[5] = mul(R[5], R[5]).
//
// In addition we keep a short (~200 char) display string per register for
// showing mismatch details; this string uses "..." when truncation is needed.

#include "ShaderFormatVectorVM.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h" // FMD5

DEFINE_LOG_CATEGORY_STATIC(LogVMSemanticDiff, Log, All);

// ---------------------------------------------------------------------------
// Simple 64-bit hash helpers (FNV-1a style)
// ---------------------------------------------------------------------------

static uint64 HashU64(uint64 V)
{
	V ^= V >> 33;
	V *= 0xff51afd7ed558ccdULL;
	V ^= V >> 33;
	V *= 0xc4ceb9fe1a85ec53ULL;
	V ^= V >> 33;
	return V;
}
static uint64 HashCombine64(uint64 A, uint64 B)
{
	return HashU64(A ^ (B * 0x9e3779b97f4a7c15ULL));
}
static uint64 HashStr64(const FString& S)
{
	uint64 H = 0xcbf29ce484222325ULL;
	for (int32 i = 0; i < S.Len(); ++i)
	{
		H ^= (uint64)(uint16)S[i];
		H *= 0x100000001b3ULL;
	}
	return H;
}

// ---------------------------------------------------------------------------
// Parsed operand / op
// ---------------------------------------------------------------------------

struct FSemOperand
{
	bool bIsReg = false;
	int32 Index = -1;
};

struct FSemOp
{
	int32 LineIdx = -1; // op index from assembly ("0 | ...", "1 | ...")
	FString Opcode;
	bool bHasDest = false;
	FSemOperand Dest;
	TArray<FSemOperand> Srcs;

	// OutputData
	int32 Dataset = -1;
	int32 Channel = -1;
	int32 OccurrenceIdx = 0;

	// External function
	FString FuncName;
	bool bIsExtFunc = false;
	// Additional output registers beyond the first (Dest).  Multi-output external
	// functions like FastMatrixToQuaternion write 4 registers; only storing Dest
	// leaves the rest stale in the forward-pass register map.
	TArray<FSemOperand> ExtraOutputs;

	// Original text after the "N | " prefix, for slice printing
	FString RawLine;
};

// ---------------------------------------------------------------------------
// Constant table
// ---------------------------------------------------------------------------

struct FConstEntry
{
	bool bIsLit = false;
	float LitVal = 0.f;
};

static TMap<int32, FConstEntry> ParseConstTable(const TArray<FString>& Lines)
{
	TMap<int32, FConstEntry> Table;
	bool bIn = false;
	bool bSawOne = false;

	for (const FString& Line : Lines)
	{
		const FString T = Line.TrimStartAndEnd();

		if (T.Contains(TEXT("Constant Table")))
		{
			bIn = true;
			bSawOne = false;
			continue;
		}
		if (T.StartsWith(TEXT("---")))
		{
			if (bIn && bSawOne)
			{
				bIn = false;
			}
			continue;
		}
		if (!bIn)
		{
			continue;
		}

		int32 Pipe = T.Find(TEXT(" | "));
		if (Pipe == INDEX_NONE)
		{
			continue;
		}

		const FString OffStr = T.Left(Pipe).TrimStartAndEnd();
		const FString NameStr = T.Mid(Pipe + 3).TrimStartAndEnd();

		if (OffStr.IsEmpty())
		{
			continue;
		}
		bool bDig = true;
		for (int32 i = 0; i < OffStr.Len(); ++i)
		{
			if (!FChar::IsDigit(OffStr[i]))
			{
				bDig = false;
				break;
			}
		}
		if (!bDig || OffStr.Contains(TEXT(".")))
		{
			continue;
		}

		const int32 Off = FCString::Atoi(*OffStr);
		bSawOne = true;

		FConstEntry E;
		if (NameStr.Equals(TEXT("True"), ESearchCase::IgnoreCase))
		{
			E.bIsLit = true;
			E.LitVal = 1.f;
		}
		else if (NameStr.Equals(TEXT("False"), ESearchCase::IgnoreCase))
		{
			E.bIsLit = true;
			E.LitVal = 0.f;
		}
		else
		{
			// Allow: leading '-', digits, '.', 'e'/'E', and '+'/'-' immediately after 'e'/'E'
			bool bNum = !NameStr.IsEmpty();
			bool bSawExp = false;
			for (int32 i = 0; i < NameStr.Len() && bNum; ++i)
			{
				TCHAR C = NameStr[i];
				if (FChar::IsDigit(C))
				{
					bSawExp = false;
					continue;
				}
				if (C == TEXT('.'))
				{
					continue;
				}
				if (C == TEXT('e') || C == TEXT('E'))
				{
					bSawExp = true;
					continue;
				}
				if ((C == TEXT('+') || C == TEXT('-')) && (i == 0 || bSawExp))
				{
					bSawExp = false;
					continue;
				}
				bNum = false;
			}
			if (bNum)
			{
				E.bIsLit = true;
				E.LitVal = (float)FCString::Atod(*NameStr);
			}
		}
		Table.Add(Off, E);
	}
	return Table;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static bool TryParseOp(const FString& Token, FSemOperand& Out)
{
	FString T = Token.TrimStartAndEnd();
	if (T.EndsWith(TEXT(",")))
	{
		T = T.LeftChop(1).TrimStartAndEnd();
	}

	auto ParseIdx = [](const FString& Inner, int32& OutIdx) -> bool
	{
		if (Inner.IsEmpty() || Inner.Contains(TEXT(".")))
		{
			return false;
		}
		for (int32 i = 0; i < Inner.Len(); ++i)
		{
			if (!FChar::IsDigit(Inner[i]))
			{
				return false;
			}
		}
		OutIdx = FCString::Atoi(*Inner);
		return true;
	};

	if (T.StartsWith(TEXT("R[")) && T.EndsWith(TEXT("]")))
	{
		if (ParseIdx(T.Mid(2, T.Len() - 3), Out.Index))
		{
			Out.bIsReg = true;
			return true;
		}
	}
	else if ((T.StartsWith(TEXT("C[")) || T.StartsWith(TEXT("L["))) && T.EndsWith(TEXT("]")))
	{
		if (ParseIdx(T.Mid(2, T.Len() - 3), Out.Index))
		{
			Out.bIsReg = false;
			return true;
		}
	}
	return false;
}

static TArray<FString> SplitArgs(const FString& S)
{
	TArray<FString> Out;
	FString Cur;
	int32 D = 0;
	for (int32 i = 0; i < S.Len(); ++i)
	{
		TCHAR C = S[i];
		if (C == TEXT('('))
		{
			++D;
			Cur += C;
		}
		else if (C == TEXT(')'))
		{
			--D;
			Cur += C;
		}
		else if (C == TEXT(',') && D == 0)
		{
			FString V = Cur.TrimStartAndEnd();
			if (!V.IsEmpty())
			{
				Out.Add(V);
			}
			Cur.Empty();
		}
		else
		{
			Cur += C;
		}
	}
	FString V = Cur.TrimStartAndEnd();
	if (!V.IsEmpty())
	{
		Out.Add(V);
	}
	return Out;
}

// ---------------------------------------------------------------------------
// Parse ops
// ---------------------------------------------------------------------------

static TArray<FSemOp> ParseOps(const TArray<FString>& Lines, const TArray<FCalledVMFunction>& FuncTable)
{
	TArray<FSemOp> Ops;
	bool bInCode = false;
	TMap<TTuple<FString, int32, int32>, int32> ChOcc;

	for (const FString& RawLine : Lines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (Line.Contains(TEXT("Byte Code")))
		{
			bInCode = true;
			continue;
		}
		if (!bInCode)
		{
			continue;
		}

		int32 Pipe = Line.Find(TEXT("| "));
		if (Pipe == INDEX_NONE)
		{
			continue;
		}

		const FString IdxStr = Line.Left(Pipe).TrimStartAndEnd();
		if (IdxStr.IsEmpty())
		{
			continue;
		}
		bool bDig = true;
		for (int32 i = 0; i < IdxStr.Len(); ++i)
		{
			if (!FChar::IsDigit(IdxStr[i]))
			{
				bDig = false;
				break;
			}
		}
		if (!bDig)
		{
			continue;
		}

		const int32 LineIdx = FCString::Atoi(*IdxStr);
		FString Text = Line.Mid(Pipe + 2).TrimStartAndEnd();
		if (Text.EndsWith(TEXT(";")))
		{
			Text = Text.LeftChop(1);
		}

		FSemOp Op;
		Op.LineIdx = LineIdx;
		Op.RawLine = Text;

		if (Text.StartsWith(TEXT("exit_stat_scope")) || Text.StartsWith(TEXT("enter_stat_scope")))
		{
			Op.Opcode = Text.Left(FMath::Max(0, Text.Find(TEXT("(")))).TrimStartAndEnd();
			if (Op.Opcode.IsEmpty())
			{
				Op.Opcode = TEXT("stat_scope");
			}
			Ops.Add(Op);
			continue;
		}

		// Parse typed OutputData variants - keep the type as the opcode so that
		// Float/Int/Half channels with the same index are tracked separately.
		if (Text.StartsWith(TEXT("OutputDataFloat(")) || Text.StartsWith(TEXT("OutputDataInt(")) || Text.StartsWith(TEXT("OutputDataHalf(")))
		{
			int32 P = Text.Find(TEXT("("));
			Op.Opcode = Text.Left(P); // "OutputDataFloat", "OutputDataInt", or "OutputDataHalf"
			FString AStr = Text.Mid(P + 1);
			if (AStr.EndsWith(TEXT(")")))
			{
				AStr = AStr.LeftChop(1);
			}
			TArray<FString> A = SplitArgs(AStr);
			if (A.Num() >= 4)
			{
				Op.Dataset = FCString::Atoi(*A[0]);
				Op.Channel = FCString::Atoi(*A[1]);
				FSemOperand Val;
				if (TryParseOp(A[3], Val))
				{
					Op.Srcs.Add(Val);
				}
				TTuple<FString, int32, int32> Key(Op.Opcode, Op.Dataset, Op.Channel);
				int32& Occ = ChOcc.FindOrAdd(Key);
				Op.OccurrenceIdx = Occ++;
				Ops.Add(Op);
			}
			continue;
		}

		const FString& NText = Text;
		if (NText.StartsWith(TEXT("R[")))
		{
			int32 Assign = NText.Find(TEXT(" = "));
			if (Assign == INDEX_NONE)
			{
				continue;
			}

			Op.bHasDest = true;
			if (!TryParseOp(NText.Left(Assign).TrimStartAndEnd(), Op.Dest))
			{
				continue;
			}

			FString Rhs = NText.Mid(Assign + 3).TrimStartAndEnd();
			int32 POpen = Rhs.Find(TEXT("("));
			if (POpen == INDEX_NONE)
			{
				continue;
			}

			Op.Opcode = Rhs.Left(POpen).TrimStartAndEnd();
			FString AStr = Rhs.Mid(POpen + 1);
			if (AStr.EndsWith(TEXT(")")))
			{
				AStr = AStr.LeftChop(1);
			}
			AStr = AStr.TrimStartAndEnd();
			if (!AStr.IsEmpty())
			{
				for (const FString& Tok : SplitArgs(AStr))
				{
					FSemOperand S;
					if (TryParseOp(Tok, S))
					{
						Op.Srcs.Add(S);
					}
				}
			}
			Ops.Add(Op);
			continue;
		}

		// External function: FuncName[funcN](args...)
		{
			int32 BOpen = NText.Find(TEXT("[func"));
			if (BOpen != INDEX_NONE)
			{
				int32 BClose = NText.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, BOpen);
				int32 POpen = (BClose != INDEX_NONE) ? NText.Find(TEXT("("), ESearchCase::CaseSensitive, ESearchDir::FromStart, BClose) : INDEX_NONE;
				if (BClose != INDEX_NONE && POpen != INDEX_NONE)
				{
					const FString FBase = NText.Left(BOpen);
					const int32 FId = FCString::Atoi(*NText.Mid(BOpen + 5, BClose - BOpen - 5));
					int32 NumOut = 1;
					if (FuncTable.IsValidIndex(FId))
					{
						NumOut = FuncTable[FId].NumOutputs;
					}

					FString AStr = NText.Mid(POpen + 1);
					if (AStr.EndsWith(TEXT(")")))
					{
						AStr = AStr.LeftChop(1);
					}
					TArray<FString> Args = SplitArgs(AStr);
					const int32 NumIn = FMath::Max(0, Args.Num() - NumOut);

					Op.Opcode = TEXT("ext_func");
					// Normalize known case discrepancies between HLSLcc and DXC assembly display names.
					// HLSLcc emits "InputDataNoadvance" (lowercase 'a'); DXC emits "InputDataNoAdvance".
					Op.FuncName = FBase.Replace(TEXT("InputDataNoadvance"), TEXT("InputDataNoAdvance"));
					Op.bIsExtFunc = true;
					for (int32 i = NumIn; i < Args.Num(); ++i)
					{
						FSemOperand O;
						if (TryParseOp(Args[i], O) && O.bIsReg)
						{
							if (!Op.bHasDest)
							{
								Op.bHasDest = true;
								Op.Dest = O;
							}
							else
							{
								Op.ExtraOutputs.Add(O);
							}
						}
					}
					for (int32 i = 0; i < NumIn; ++i)
					{
						FSemOperand S;
						if (TryParseOp(Args[i], S))
						{
							Op.Srcs.Add(S);
						}
					}
					Ops.Add(Op);
					continue;
				}
			}
		}

		Op.Opcode = NText;
		Ops.Add(Op);
	}
	return Ops;
}

// ---------------------------------------------------------------------------
// Expression representation
//
// We use a 64-bit content hash (ExprHash) for comparison, plus a short
// display string (<= DisplayMaxLen chars) for human-readable mismatch output.
// ---------------------------------------------------------------------------

static constexpr int32 DisplayMaxLen = 300;

struct FExprVal
{
	uint64 Hash = 0;
	FString Display; // truncated if the full string would exceed DisplayMaxLen
	bool bIsLit = false;
	float LitVal = 0.f;

	// Square-accumulation chain tracking.
	// When bIsSqSum is true this value was produced by a mul(A,A) or
	// mad(A,A,C) chain.  SqTermHashes is the sorted set of squared-term
	// hashes; SqBaseHash is the non-squared addend (0 = no addend).
	// Keeping these lets us merge chains regardless of component order,
	// making  mad(a,a, mad(b,b, mul(c,c)))  ==  mad(b,b, mad(a,a, mul(c,c))).
	bool bIsSqSum = false;
	TArray<uint64> SqTermHashes; // sorted
	uint64 SqBaseHash = 0;
};

static bool IsCommutative(const FString& Op)
{
	return Op == TEXT("add") || Op == TEXT("mul") || Op == TEXT("min") || Op == TEXT("max") || Op == TEXT("addi") || Op == TEXT("muli")
	    || Op == TEXT("mini") || Op == TEXT("maxi");
}

// Seeds for leaf types
static constexpr uint64 LIT_SEED = 0xAAAAAAAAAAAAAAAAULL;
static constexpr uint64 CBUF_SEED = 0xBBBBBBBBBBBBBBBBULL;
static constexpr uint64 UNDEF_SEED = 0xCCCCCCCCCCCCCCCCULL;
static constexpr uint64 EXEC_SEED = 0xDDDDDDDDDDDDDDDDULL;

static FExprVal MakeLeafLit(float V)
{
	FExprVal E;
	uint32 Bits;
	FMemory::Memcpy(&Bits, &V, 4);
	E.Hash = HashCombine64(LIT_SEED, (uint64)Bits);
	E.Display = FString::Printf(TEXT("lit(%.6g)"), V);
	E.bIsLit = true;
	E.LitVal = V;
	return E;
}
static FExprVal MakeLeafCbuf(int32 Offset)
{
	FExprVal E;
	E.Hash = HashCombine64(CBUF_SEED, (uint64)Offset);
	E.Display = FString::Printf(TEXT("cbuf(%d)"), Offset);
	return E;
}
static FExprVal MakeLeafUndef(int32 Reg)
{
	FExprVal E;
	E.Hash = HashCombine64(UNDEF_SEED, (uint64)Reg);
	E.Display = FString::Printf(TEXT("undef_R%d"), Reg);
	return E;
}
static FExprVal MakeLeafExecIndex(const FString& Opcode)
{
	FExprVal E;
	E.Hash = HashCombine64(EXEC_SEED, HashStr64(Opcode));
	E.Display = Opcode;
	return E;
}

// Build a display string for an op with children, truncating at DisplayMaxLen
static FString BuildDisplay(const FString& OpName, const TArray<FExprVal>& Kids)
{
	FString R = OpName + TEXT("(");
	for (int32 i = 0; i < Kids.Num(); ++i)
	{
		if (i > 0)
		{
			R += TEXT(", ");
		}
		if (R.Len() + Kids[i].Display.Len() + 4 > DisplayMaxLen)
		{
			R += TEXT("...");
			break;
		}
		R += Kids[i].Display;
	}
	R += TEXT(")");
	if (R.Len() > DisplayMaxLen)
	{
		R = R.Left(DisplayMaxLen - 3) + TEXT("...");
	}
	return R;
}

// Compute the hash for a literal float constant (shared with MakeLeafLit).
static uint64 LitHash(float V)
{
	uint32 Bits;
	FMemory::Memcpy(&Bits, &V, 4);
	return HashCombine64(LIT_SEED, (uint64)Bits);
}

// Canonical hash for a sum-of-squares: hash of sorted squared-term hashes
// combined with the base addend hash.  Distinct seed prevents collision with
// normal op hashes.
static constexpr uint64 SQ_SUM_SEED = 0xEEEEEEEEEEEEEEEEULL;
static uint64 SqSumHash(const TArray<uint64>& SortedTerms, uint64 BaseHash)
{
	uint64 H = SQ_SUM_SEED;
	for (uint64 T : SortedTerms)
	{
		H = HashCombine64(H, T);
	}
	return HashCombine64(H, BaseHash);
}

static FExprVal MakeOp(const FString& OpName, TArray<FExprVal>& Kids)
{
	// Literal-literal constant folding: when both operands are known float
	// constants we can evaluate at analysis time.  DXC sometimes expands a
	// precomputed constant into its constituent arithmetic (e.g. 2pi expanded
	// as mul(pi/180, 360)) while HLSLcc uses the precomputed value.  Both
	// evaluate to the same IEEE float32, so folding produces matching hashes.
	if (Kids.Num() == 2 && Kids[0].bIsLit && Kids[1].bIsLit)
	{
		const float A = Kids[0].LitVal, B = Kids[1].LitVal;
		float R = 0.f;
		bool bFolded = true;
		if (OpName == TEXT("add") || OpName == TEXT("addi"))
		{
			R = A + B;
		}
		else if (OpName == TEXT("sub") || OpName == TEXT("subi"))
		{
			R = A - B;
		}
		else if (OpName == TEXT("mul") || OpName == TEXT("muli"))
		{
			R = A * B;
		}
		else if (OpName == TEXT("div") || OpName == TEXT("divi"))
		{
			R = (B != 0.f) ? A / B : 0.f;
		}
		else if (OpName == TEXT("min") || OpName == TEXT("mini"))
		{
			R = FMath::Min(A, B);
		}
		else if (OpName == TEXT("max") || OpName == TEXT("maxi"))
		{
			R = FMath::Max(A, B);
		}
		else
		{
			bFolded = false;
		}
		if (bFolded)
		{
			return MakeLeafLit(R);
		}
	}
	if (Kids.Num() == 3 && Kids[0].bIsLit && Kids[1].bIsLit && Kids[2].bIsLit)
	{
		if (OpName == TEXT("mad"))
		{
			return MakeLeafLit(Kids[0].LitVal * Kids[1].LitVal + Kids[2].LitVal);
		}
	}

	// Algebraic identity folding for patterns that DXC simplifies but HLSLcc preserves:
	//
	//   mad(A, lit(0), B) == B         (A*0+B = B)    <- sphere Z component
	//   mad(A, B, lit(0)) == mul(A, B) (A*B+0 = A*B)  <- sphere X/Y components
	//   add(A, lit(0))    == A         (A+0 = A)       <- lon cos+0 intermediate
	//   add(lit(0), A)    == A
	//
	if (OpName == TEXT("mad") && Kids.Num() == 3)
	{
		if (Kids[1].Hash == LitHash(0.0f))
		{
			return Kids[2]; // mad(A, 0, B) = B
		}
		if (Kids[0].Hash == LitHash(0.0f))
		{
			return Kids[2]; // mad(0, A, B) = B
		}
		if (Kids[2].Hash == LitHash(0.0f))
		{
			// mad(A, B, 0) = mul(A, B)
			TArray<FExprVal> MulKids = { Kids[0], Kids[1] };
			return MakeOp(TEXT("mul"), MulKids);
		}
		if (Kids[1].Hash == LitHash(1.0f))
		{
			// mad(A, 1, B) = add(A, B)
			TArray<FExprVal> AddKids = { Kids[0], Kids[2] };
			return MakeOp(TEXT("add"), AddKids);
		}
		if (Kids[0].Hash == LitHash(1.0f))
		{
			// mad(1, A, B) = add(A, B)
			TArray<FExprVal> AddKids = { Kids[1], Kids[2] };
			return MakeOp(TEXT("add"), AddKids);
		}
		// General: mad(A, B, C) = add(mul(A, B), C)  - canonical form so both backends hash identically.
		{
			TArray<FExprVal> MulKids = { Kids[0], Kids[1] };
			FExprVal MulNode = MakeOp(TEXT("mul"), MulKids);
			TArray<FExprVal> AddKids = { MulNode, Kids[2] };
			return MakeOp(TEXT("add"), AddKids);
		}
	}
	if (OpName == TEXT("add") && Kids.Num() == 2)
	{
		if (Kids[1].Hash == LitHash(0.0f))
		{
			return Kids[0]; // A+0 = A
		}
		if (Kids[0].Hash == LitHash(0.0f))
		{
			return Kids[1]; // 0+A = A
		}
	}
	if (OpName == TEXT("mul") && Kids.Num() == 2)
	{
		if (Kids[1].Hash == LitHash(0.0f))
		{
			return MakeLeafLit(0.0f); // A*0 = 0
		}
		if (Kids[0].Hash == LitHash(0.0f))
		{
			return MakeLeafLit(0.0f); // 0*A = 0
		}
		if (Kids[1].Hash == LitHash(1.0f))
		{
			return Kids[0]; // A*1 = A
		}
		if (Kids[0].Hash == LitHash(1.0f))
		{
			return Kids[1]; // 1*A = A
		}
	}
	// div(A, lit(C)) = mul(A, lit(1/C)) - normalise so both forms hash identically.
	// DXC sometimes emits mul(rcp(C), X) while HLSLcc emits div(X, C); folding to the
	// mul form means the commutative sort produces the same hash for both.
	if (OpName == TEXT("div") && Kids.Num() == 2)
	{
		if (Kids[1].bIsLit && Kids[1].LitVal != 0.0f)
		{
			const float Rcp = 1.0f / Kids[1].LitVal;
			TArray<FExprVal> MulKids = { Kids[0], MakeLeafLit(Rcp) };
			return MakeOp(TEXT("mul"), MulKids);
		}
	}
	// select(cond, X, X) = X - both branches identical; DXC folds this, HLSLcc may not.
	if (OpName == TEXT("select") && Kids.Num() == 3)
	{
		if (Kids[1].Hash == Kids[2].Hash)
		{
			return Kids[1];
		}
	}

	// Boolean identity folding: DXC sometimes emits redundant logic_and(true,X)
	// or logic_or(X,false) wrappers around conditions that HLSLcc omits.
	//   logic_and(lit(1), X) = X      logic_and(X, lit(1)) = X
	//   logic_or(lit(0), X)  = X      logic_or(X, lit(0))  = X
	//   logic_and(lit(0), X) = lit(0) logic_and(X, lit(0)) = lit(0)
	//   logic_or(lit(1), X)  = lit(1) logic_or(X, lit(1))  = lit(1)
	if (Kids.Num() == 2)
	{
		const uint64 LitZero = LitHash(0.0f);
		const uint64 LitOne = LitHash(1.0f);
		if (OpName == TEXT("logic_and"))
		{
			if (Kids[0].Hash == LitOne)
			{
				return Kids[1]; // 1 AND X = X
			}
			if (Kids[1].Hash == LitOne)
			{
				return Kids[0]; // X AND 1 = X
			}
			if (Kids[0].Hash == LitZero)
			{
				return MakeLeafLit(0.0f); // 0 AND X = 0
			}
			if (Kids[1].Hash == LitZero)
			{
				return MakeLeafLit(0.0f); // X AND 0 = 0
			}
		}
		if (OpName == TEXT("logic_or"))
		{
			if (Kids[0].Hash == LitZero)
			{
				return Kids[1]; // 0 OR X = X
			}
			if (Kids[1].Hash == LitZero)
			{
				return Kids[0]; // X OR 0 = X
			}
			if (Kids[0].Hash == LitOne)
			{
				return MakeLeafLit(1.0f); // 1 OR X = 1
			}
			if (Kids[1].Hash == LitOne)
			{
				return MakeLeafLit(1.0f); // X OR 1 = 1
			}
		}
	}

	// Square-accumulation normalization.
	//
	// Both compilers compute dot(v,v) = vx^2+vy^2+vz^2 as a chain:
	//   mul(A, A)          -> A^2
	//   mad(B, B, A^2)      -> B^2 + A^2
	//   mad(C, C, B^2+A^2)   -> C^2 + B^2 + A^2
	//
	// but may start with different components (HLSLcc: Y first; DXC: X first).
	// We flatten the chain, sort the squared-term hashes, and produce a single
	// canonical hash so the two forms compare equal.
	if (OpName == TEXT("mul") && Kids.Num() == 2 && Kids[0].Hash == Kids[1].Hash)
	{
		FExprVal E;
		E.bIsSqSum = true;
		E.SqTermHashes.Add(Kids[0].Hash);
		// single term - already sorted
		E.SqBaseHash = 0;
		E.Hash = SqSumHash(E.SqTermHashes, 0);
		E.Display = BuildDisplay(OpName, Kids);
		return E;
	}
	if (OpName == TEXT("mad") && Kids.Num() == 3 && Kids[0].Hash == Kids[1].Hash)
	{
		FExprVal E;
		E.bIsSqSum = true;
		E.SqTermHashes.Add(Kids[0].Hash);
		if (Kids[2].bIsSqSum)
		{
			E.SqTermHashes.Append(Kids[2].SqTermHashes);
			E.SqBaseHash = Kids[2].SqBaseHash;
		}
		else
		{
			E.SqBaseHash = Kids[2].Hash;
		}
		E.SqTermHashes.Sort();
		E.Hash = SqSumHash(E.SqTermHashes, E.SqBaseHash);
		E.Display = BuildDisplay(OpName, Kids);
		return E;
	}

	FExprVal E;
	if (IsCommutative(OpName))
	{
		// Sort children by hash for canonical commutative form
		Kids.Sort(
		    [](const FExprVal& A, const FExprVal& B)
		    {
			    return A.Hash < B.Hash;
		    }
		);
	}
	uint64 H = HashStr64(OpName);
	for (const FExprVal& K : Kids)
	{
		H = HashCombine64(H, K.Hash);
	}
	E.Hash = H;
	E.Display = BuildDisplay(OpName, Kids);
	return E;
}

// ---------------------------------------------------------------------------
// Forward-pass expression evaluator
// ---------------------------------------------------------------------------

struct FChannelOutput
{
	FString Type; // "Float", "Int", or "Half"
	int32 Dataset = 0;
	int32 Channel = 0;
	int32 OccurrenceIdx = 0;
	FExprVal Expr;
};

static TArray<FChannelOutput> BuildOutputs(const TArray<FSemOp>& Ops, const TMap<int32, FConstEntry>& ConstTable)
{
	// RegVal[N] = current expression value for R[N]
	TMap<int32, FExprVal> RegVal;

	auto OperandVal = [&](const FSemOperand& Src) -> FExprVal
	{
		if (Src.bIsReg)
		{
			const FExprVal* V = RegVal.Find(Src.Index);
			return V ? *V : MakeLeafUndef(Src.Index);
		}
		const FConstEntry* E = ConstTable.Find(Src.Index);
		if (E && E->bIsLit)
		{
			return MakeLeafLit(E->LitVal);
		}
		return MakeLeafCbuf(Src.Index);
	};

	TArray<FChannelOutput> Outputs;

	for (const FSemOp& Op : Ops)
	{
		if (Op.Opcode.StartsWith(TEXT("OutputData")))
		{
			if (Op.Srcs.Num() > 0)
			{
				FChannelOutput Out;
				Out.Type = Op.Opcode; // "OutputDataFloat", "OutputDataInt", etc.
				Out.Dataset = Op.Dataset;
				Out.Channel = Op.Channel;
				Out.OccurrenceIdx = Op.OccurrenceIdx;
				Out.Expr = OperandVal(Op.Srcs[0]);
				Outputs.Add(MoveTemp(Out));
			}
			continue;
		}

		if (!Op.bHasDest || !Op.Dest.bIsReg)
		{
			continue;
		}
		const int32 Dest = Op.Dest.Index;

		FExprVal Val;

		if (Op.Srcs.Num() == 0)
		{
			Val = MakeLeafExecIndex(Op.Opcode);
			RegVal.Add(Dest, Val);
			// Multi-output ext funcs: give each extra output a unique exec-leaf as well.
			for (int32 EI = 0; EI < Op.ExtraOutputs.Num(); ++EI)
			{
				if (Op.ExtraOutputs[EI].bIsReg)
				{
					RegVal.Add(Op.ExtraOutputs[EI].Index, MakeLeafExecIndex(Op.Opcode + TEXT("_out") + FString::FromInt(EI + 1)));
				}
			}
		}
		else
		{
			TArray<FExprVal> Kids;
			Kids.Reserve(Op.Srcs.Num());
			for (const FSemOperand& Src : Op.Srcs)
			{
				Kids.Add(OperandVal(Src));
			}
			const FString& Name = Op.bIsExtFunc ? Op.FuncName : Op.Opcode;
			Val = MakeOp(Name, Kids);
			RegVal.Add(Dest, Val);

			// For multi-output external functions (e.g. FastMatrixToQuaternion with 4 outputs),
			// define each extra output register with a distinct expression indexed by output slot.
			// Without this, stale pre-call values linger in RegVal for the extra output registers,
			// causing downstream ops to fold to wrong literals or report undef.
			for (int32 EI = 0; EI < Op.ExtraOutputs.Num(); ++EI)
			{
				if (Op.ExtraOutputs[EI].bIsReg)
				{
					TArray<FExprVal> ExtraKids = Kids; // same inputs, different output slot
					RegVal.Add(Op.ExtraOutputs[EI].Index, MakeOp(Name + TEXT("_out") + FString::FromInt(EI + 1), ExtraKids));
				}
			}
		}
	}

	return Outputs;
}

// ---------------------------------------------------------------------------
// Top-level
// ---------------------------------------------------------------------------

struct FParsedAsm
{
	TMap<int32, FConstEntry> ConstTable;
	TArray<FSemOp> Ops;
	TArray<FChannelOutput> Outputs;
};

static FParsedAsm ParseAssembly(const FString& AsmStr, const TArray<FCalledVMFunction>& FuncTable)
{
	TArray<FString> Lines;
	AsmStr.ParseIntoArrayLines(Lines, /*bCullEmpty=*/false);

	FParsedAsm R;
	R.ConstTable = ParseConstTable(Lines);
	R.Ops = ParseOps(Lines, FuncTable);
	R.Outputs = BuildOutputs(R.Ops, R.ConstTable);
	return R;
}

// ---------------------------------------------------------------------------
// Channel slicer - backward dataflow from one OutputData op
// ---------------------------------------------------------------------------

// Returns the slice as a multi-line string (for both log and file output).
// Type must be one of "OutputDataFloat", "OutputDataInt", or "OutputDataHalf".
static FString SliceChannel(const FParsedAsm& Asm, const FString& Type, int32 Dataset, int32 Channel, int32 Occurrence, const TCHAR* Label)
{
	const TArray<FSemOp>& Ops = Asm.Ops;

	// Find the target OutputData op index
	int32 TargetIdx = INDEX_NONE;
	for (int32 i = 0; i < Ops.Num(); ++i)
	{
		const FSemOp& Op = Ops[i];
		if (Op.Opcode == Type && Op.Dataset == Dataset && Op.Channel == Channel && Op.OccurrenceIdx == Occurrence)
		{
			TargetIdx = i;
			break;
		}
	}

	if (TargetIdx == INDEX_NONE)
	{
		return FString::Printf(TEXT("[%s] channel %s ds=%d ch=%d occ=%d not found\n"), Label, *Type, Dataset, Channel, Occurrence);
	}

	// Backward dataflow: seed with the source register of OutputData
	TSet<int32> LiveRegs;
	for (const FSemOperand& S : Ops[TargetIdx].Srcs)
	{
		if (S.bIsReg)
		{
			LiveRegs.Add(S.Index);
		}
	}

	TArray<bool> InSlice;
	InSlice.SetNumZeroed(Ops.Num());
	InSlice[TargetIdx] = true;

	for (int32 i = TargetIdx - 1; i >= 0; --i)
	{
		const FSemOp& Op = Ops[i];

		if (!Op.bHasDest || !Op.Dest.bIsReg)
		{
			continue;
		}

		// Check if this op defines any currently-live register (primary or extra outputs).
		const int32 DestReg = Op.Dest.Index;
		bool bDefinesLive = LiveRegs.Contains(DestReg);
		if (!bDefinesLive)
		{
			for (const FSemOperand& EO : Op.ExtraOutputs)
			{
				if (EO.bIsReg && LiveRegs.Contains(EO.Index))
				{
					bDefinesLive = true;
					break;
				}
			}
		}
		if (!bDefinesLive)
		{
			continue;
		}

		InSlice[i] = true;
		LiveRegs.Remove(DestReg);
		for (const FSemOperand& EO : Op.ExtraOutputs)
		{
			if (EO.bIsReg)
			{
				LiveRegs.Remove(EO.Index);
			}
		}
		for (const FSemOperand& Src : Op.Srcs)
		{
			if (Src.bIsReg)
			{
				LiveRegs.Add(Src.Index);
			}
		}
	}

	int32 SliceCount = 0;
	for (bool b : InSlice)
	{
		if (b)
		{
			++SliceCount;
		}
	}

	FString Out;
	Out += FString::Printf(TEXT("=== %s  %s ds=%d ch=%d occ=%d  (%d / %d ops) ===\n"), Label, *Type, Dataset, Channel, Occurrence, SliceCount, Ops.Num());

	for (int32 i = 0; i < Ops.Num(); ++i)
	{
		if (!InSlice[i])
		{
			continue;
		}
		Out += FString::Printf(TEXT("%4d | %s\n"), Ops[i].LineIdx, *Ops[i].RawLine);
	}
	Out += TEXT("\n");
	return Out;
}

// ---------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------

void PrintChannelSlice(
    const FVectorVMCompilationOutput& HLSLcc,
    const FVectorVMCompilationOutput& DXC,
    int32 Dataset,
    int32 Channel,
    int32 Occurrence,
    const TCHAR* OutPath,
    const TCHAR* Type
)
{
	FParsedAsm AsmH = ParseAssembly(HLSLcc.AssemblyAsString, HLSLcc.CalledVMFunctionTable);
	FParsedAsm AsmD = ParseAssembly(DXC.AssemblyAsString, DXC.CalledVMFunctionTable);

	const FString TypeStr(Type);
	FString HSlice = SliceChannel(AsmH, TypeStr, Dataset, Channel, Occurrence, TEXT("HLSLcc"));
	FString DSlice = SliceChannel(AsmD, TypeStr, Dataset, Channel, Occurrence, TEXT("DXC"));

	FString Combined = FString::Printf(TEXT("Channel slice  %s ds=%d ch=%d occ=%d\n\n"), Type, Dataset, Channel, Occurrence);
	Combined += HSlice;
	Combined += DSlice;

	if (FFileHelper::SaveStringToFile(Combined, OutPath))
	{
		UE_LOGF(LogVMSemanticDiff, Display,
			"Channel slice %ls ds=%d ch=%d occ=%d written to: %ls",
			Type, Dataset, Channel, Occurrence, OutPath);
	}
	else
	{
		UE_LOGF(LogVMSemanticDiff, Warning,
			"Failed to write slice to: %ls", OutPath);
	}
}

void PrintSemanticDiff(const FVectorVMCompilationOutput& HLSLcc, const FVectorVMCompilationOutput& DXC)
{
	UE_LOGF(LogVMSemanticDiff, Display, "");
	UE_LOGF(LogVMSemanticDiff, Display, "========================================");
	UE_LOGF(LogVMSemanticDiff, Display, "  Semantic diff  (HLSLcc vs DXC)");
	UE_LOGF(LogVMSemanticDiff, Display, "========================================");

	if (HLSLcc.AssemblyAsString.IsEmpty() || DXC.AssemblyAsString.IsEmpty())
	{
		UE_LOGF(LogVMSemanticDiff, Display, "Semantic diff: skipped (no assembly text)");
		return;
	}

	FParsedAsm AsmH = ParseAssembly(HLSLcc.AssemblyAsString, HLSLcc.CalledVMFunctionTable);
	FParsedAsm AsmD = ParseAssembly(DXC.AssemblyAsString, DXC.CalledVMFunctionTable);

	UE_LOGF(LogVMSemanticDiff, Display, "  HLSLcc: %d output channels parsed",
		AsmH.Outputs.Num());
	UE_LOGF(LogVMSemanticDiff, Display, "  DXC:    %d output channels parsed",
		AsmD.Outputs.Num());

	TMap<TTuple<FString, int32, int32, int32>, int32> DxcIdx;
	for (int32 i = 0; i < AsmD.Outputs.Num(); ++i)
	{
		const FChannelOutput& O = AsmD.Outputs[i];
		DxcIdx.Add(MakeTuple(O.Type, O.Dataset, O.Channel, O.OccurrenceIdx), i);
	}

	int32 NMatch = 0, NMismatch = 0, NUnH = 0, NUnD = 0;

	for (const FChannelOutput& H : AsmH.Outputs)
	{
		const int32* DIdx = DxcIdx.Find(MakeTuple(H.Type, H.Dataset, H.Channel, H.OccurrenceIdx));
		if (!DIdx)
		{
			++NUnH;
			UE_LOGF(LogVMSemanticDiff, Display,
				"  ch(%ls ds=%d ch=%d occ=%d): [UNMATCHED - HLSLcc only]",
				*H.Type, H.Dataset, H.Channel, H.OccurrenceIdx);
			continue;
		}

		const FChannelOutput& D = AsmD.Outputs[*DIdx];
		if (H.Expr.Hash == D.Expr.Hash)
		{
			++NMatch;
			UE_LOGF(LogVMSemanticDiff, Display,
				"  ch(%ls ds=%d ch=%d occ=%d): [MATCH]  %ls",
				*H.Type, H.Dataset, H.Channel, H.OccurrenceIdx, *H.Expr.Display);
		}
		else
		{
			++NMismatch;
			UE_LOGF(LogVMSemanticDiff, Display,
				"  ch(%ls ds=%d ch=%d occ=%d): [MISMATCH]",
				*H.Type, H.Dataset, H.Channel, H.OccurrenceIdx);
			UE_LOGF(LogVMSemanticDiff, Display, "    HLSLcc: %ls", *H.Expr.Display);
			UE_LOGF(LogVMSemanticDiff, Display, "    DXC:    %ls", *D.Expr.Display);

			// PrintChannelSlice(HLSLcc, DXC, H.Dataset, H.Channel, H.OccurrenceIdx, *FString::Printf(TEXT("e:/temp/channel_diffs/ch_%s_%d.txt"), *H.Type, H.Channel), *H.Type);
		}
	}

	// Report DXC-only channels
	TSet<TTuple<FString, int32, int32, int32>> HKeys;
	for (const FChannelOutput& H : AsmH.Outputs)
	{
		HKeys.Add(MakeTuple(H.Type, H.Dataset, H.Channel, H.OccurrenceIdx));
	}
	for (const FChannelOutput& D : AsmD.Outputs)
	{
		if (!HKeys.Contains(MakeTuple(D.Type, D.Dataset, D.Channel, D.OccurrenceIdx)))
		{
			++NUnD;
			UE_LOGF(LogVMSemanticDiff, Display,
				"  ch(%ls ds=%d ch=%d occ=%d): [UNMATCHED - DXC only]",
				*D.Type, D.Dataset, D.Channel, D.OccurrenceIdx);
		}
	}

	UE_LOGF(LogVMSemanticDiff, Display, "");
	const int32 Total = NMatch + NMismatch + NUnH + NUnD;
	if (NMismatch == 0 && NUnH == 0 && NUnD == 0)
	{
		UE_LOGF(LogVMSemanticDiff, Display,
			"Semantic diff: %d/%d channels match  [SEMANTIC OK]",
			NMatch, NMatch);
	}
	else
	{
		UE_LOGF(LogVMSemanticDiff, Display,
			"Semantic diff: %d/%d channels match  [SEMANTIC MISMATCH - %d differ, %d unmatched-H, %d unmatched-D]",
			NMatch, Total, NMismatch, NUnH, NUnD);
	}
}
