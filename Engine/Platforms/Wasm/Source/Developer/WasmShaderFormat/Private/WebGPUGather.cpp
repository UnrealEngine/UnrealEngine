// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebGPUGather.h"

namespace UE::WebGPUShaderFormat
{
	namespace Gather
	{
		// WebGPU's default maxUniformBuffersPerShaderStage
		static constexpr int32 MaxUniformBuffersPerStage = 12;

		static bool IsIdentifierChar(TCHAR C)
		{
			return FChar::IsAlnum(C) || C == TEXT('_');
		}

		static bool ContainsIdentifierStartingWith(const FString& Text, const TCHAR* Prefix)
		{
			int32 At = Text.Find(Prefix, ESearchCase::CaseSensitive);
			while (At != INDEX_NONE)
			{
				if (At == 0 || !IsIdentifierChar(Text[At - 1]))
				{
					return true;
				}

				At = Text.Find(Prefix, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
			}

			return false;
		}

		static bool IsMemberDeclaration(const FString& Text, int32 At, int32 Length)
		{
			int32 Before = At - 1;
			while (Before >= 0 && Text[Before] == TEXT(' '))
			{
				--Before;
			}

			if (Before >= 0 && Text[Before] != TEXT('\n'))
			{
				return false;
			}

			int32 After = At + Length;
			while (After < Text.Len() && Text[After] == TEXT(' '))
			{
				++After;
			}

			return After < Text.Len() && Text[After] == TEXT(':');
		}

		// Whole-word occurrences of Name (not after an identifier character or a '.', not before an identifier character), struct member declarations excluded
		static int32 CountWord(const FString& Text, const FString& Name)
		{
			int32 Count = 0;
			for (int32 At = Text.Find(Name, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Text.Find(Name, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Name.Len()))
			{
				const bool bStart = At == 0 || (!IsIdentifierChar(Text[At - 1]) && Text[At - 1] != TEXT('.'));
				const bool bEnd = At + Name.Len() >= Text.Len() || !IsIdentifierChar(Text[At + Name.Len()]);
				Count += bStart && bEnd && !IsMemberDeclaration(Text, At, Name.Len()) ? 1 : 0;
			}
			return Count;
		}

		static int32 CountExact(const FString& Text, const FString& Form)
		{
			int32 Count = 0;
			for (int32 At = Text.Find(Form, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Text.Find(Form, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Form.Len()))
			{
				++Count;
			}
			return Count;
		}

		// Whether the index access `Name.Field[` at At reads a value (not after a unary `&`, with any parentheses between, which takes its address)
		static bool IsValueAccess(const FString& Text, int32 At)
		{
			if (At > 0 && (IsIdentifierChar(Text[At - 1]) || Text[At - 1] == TEXT('.')))
			{
				return false;
			}
			int32 Before = At - 1;
			while (Before >= 0 && (Text[Before] == TEXT(' ') || Text[Before] == TEXT('(')))
			{
				--Before;
			}

			if (Before < 0 || Text[Before] != TEXT('&'))
			{
				return true;
			}

			int32 Operand = Before - 1;
			while (Operand >= 0 && Text[Operand] == TEXT(' '))
			{
				--Operand;
			}

			const bool bIsBinaryOperator = Operand >= 0 && (IsIdentifierChar(Text[Operand]) || Text[Operand] == TEXT(')') || Text[Operand] == TEXT(']') || Text[Operand] == TEXT('&'));
			return bIsBinaryOperator;
		}

		struct FWordType
		{
			FString Scalar;
			int32 Components = 1;

			FString GetName() const
			{
				return Components == 1 ? Scalar : FString::Printf(TEXT("vec%d<%s>"), Components, *Scalar);
			}
			int32 GetAlignWords() const
			{
				return Components == 1 ? 1 : (Components == 2 ? 2 : 4);
			}
		};

		static bool ParseWordType(const FString& Type, FWordType& Out)
		{
			for (const TCHAR* Scalar : { TEXT("u32"), TEXT("i32"), TEXT("f32") })
			{
				if (Type.Equals(Scalar, ESearchCase::CaseSensitive))
				{
					Out = { Scalar, 1 };
					return true;
				}

				for (int32 N = 2; N <= 4; ++N)
				{
					const FString Vector = FString::Printf(TEXT("vec%d<%s>"), N, Scalar);
					const FString Shorthand = FString::Printf(TEXT("vec%d%c"), N, Scalar[0]);
					if (Type.Equals(Vector, ESearchCase::CaseSensitive) || Type.Equals(Shorthand, ESearchCase::CaseSensitive))
					{
						Out = { Scalar, N };
						return true;
					}
				}
			}
			return false;
		}

		struct FMember
		{
			FString Name;
			FWordType Type;
			int32 OffsetWords = 0;
		};

		struct FElement
		{
			// Empty for a scalar or vector element
			FString StructName;
			TArray<FMember> Members;
			int32 StrideWords = 1;
		};

		// The members of `struct Name { A : T, ... }` as written, or false when it is not found or has member attributes
		static bool ParseStruct(const FString& Wgsl, const FString& Name, TArray<TPair<FString, FString>>& OutMembers)
		{
			const FString Head = TEXT("struct ") + Name + TEXT(" {");
			int32 At = Wgsl.Find(Head, ESearchCase::CaseSensitive);
			while (At != INDEX_NONE && At > 0 && IsIdentifierChar(Wgsl[At - 1]))
			{
				At = Wgsl.Find(Head, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Head.Len());
			}
			const int32 Close = At == INDEX_NONE ? INDEX_NONE : Wgsl.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Head.Len());
			if (Close == INDEX_NONE)
			{
				return false;
			}
			const FString Body = Wgsl.Mid(At + Head.Len(), Close - At - Head.Len());
			if (Body.Contains(TEXT("@")))
			{
				return false;
			}
			TArray<FString> Lines;
			Body.ParseIntoArray(Lines, TEXT(","));
			for (FString& Line : Lines)
			{
				Line.TrimStartAndEndInline();
				if (Line.IsEmpty())
				{
					continue;
				}
				FString MemberName, MemberType;
				if (!Line.Split(TEXT(":"), &MemberName, &MemberType))
				{
					return false;
				}
				OutMembers.Emplace(MemberName.TrimStartAndEnd(), MemberType.TrimStartAndEnd());
			}
			return OutMembers.Num() > 0;
		}

		// `struct Wrapper { Field : array<T>, }` where T is a 32-bit scalar or vector, or a struct of them laid out as WGSL lays out storage
		static bool ParseArray(const FString& Wgsl, const FString& Wrapper, FString& OutField, FElement& OutElement)
		{
			TArray<TPair<FString, FString>> WrapperMembers;
			if (!ParseStruct(Wgsl, Wrapper, WrapperMembers) || WrapperMembers.Num() != 1)
			{
				return false;
			}
			const FString& Type = WrapperMembers[0].Value;
			if (!Type.StartsWith(TEXT("array<")) || !Type.EndsWith(TEXT(">")) || Type.Contains(TEXT(",")))
			{
				return false;
			}
			OutField = WrapperMembers[0].Key;
			const FString ElementType = Type.Mid(6, Type.Len() - 7).TrimStartAndEnd();
			FWordType Word;
			if (ParseWordType(ElementType, Word))
			{
				OutElement.Members.Add({ FString(), Word, 0 });
				OutElement.StrideWords = Word.GetAlignWords() == 4 ? 4 : Word.Components;
				return true;
			}
			TArray<TPair<FString, FString>> Members;
			if (!ParseStruct(Wgsl, ElementType, Members))
			{
				return false;
			}
			OutElement.StructName = ElementType;
			int32 Offset = 0;
			int32 MaxAlignWords = 1;
			for (const TPair<FString, FString>& Member : Members)
			{
				if (!ParseWordType(Member.Value, Word))
				{
					return false;
				}
				Offset = Align(Offset, Word.GetAlignWords());
				OutElement.Members.Add({ Member.Key, Word, Offset });
				Offset += Word.Components;
				MaxAlignWords = FMath::Max(MaxAlignWords, Word.GetAlignWords());
			}
			OutElement.StrideWords = Align(Offset, MaxAlignWords);
			return true;
		}

		struct FCandidate
		{
			int32 TableIndex = INDEX_NONE;
			FGatherDeclaration Declaration;
			FString Field;
			FElement Element;
			int32 Uses = 0;
			// Tint's pointer lets into the array (`let P = &(Name.Field[i]);`, read only as `*(P)`)
			TArray<FString> Pointers;
		};

		static bool FindCandidate(const FString& Wgsl, const FGatherDeclaration& Declaration, FCandidate& Candidate)
		{
			if (!ParseArray(Wgsl, Declaration.Type, Candidate.Field, Candidate.Element))
			{
				return false;
			}
			const FString Access = Declaration.Name + TEXT(".") + Candidate.Field + TEXT("[");
			int32 Loads = 0;
			for (int32 At = Wgsl.Find(Access, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Wgsl.Find(Access, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Access.Len()))
			{
				Loads += IsValueAccess(Wgsl, At) ? 1 : 0;
			}
			const int32 Lengths = CountExact(Wgsl, TEXT("arrayLength(&(") + Declaration.Name + TEXT(".") + Candidate.Field + TEXT("))"))
				+ CountExact(Wgsl, TEXT("arrayLength(&") + Declaration.Name + TEXT(".") + Candidate.Field + TEXT(")"));

			// The buffer is read-only, so a pointer let can hold the loaded value instead, when its name is used nowhere else
			const FString PointerForm = TEXT(" = &(") + Access;
			int32 PointerLets = 0;
			for (int32 At = Wgsl.Find(PointerForm, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Wgsl.Find(PointerForm, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + PointerForm.Len()))
			{
				int32 NameStart = At;
				while (NameStart > 0 && IsIdentifierChar(Wgsl[NameStart - 1]))
				{
					--NameStart;
				}
				if (NameStart == At || NameStart < 4 || !Wgsl.Mid(NameStart - 4, 4).Equals(TEXT("let "), ESearchCase::CaseSensitive) || (NameStart > 4 && IsIdentifierChar(Wgsl[NameStart - 5])))
				{
					return false;
				}
				++PointerLets;
				const FString Pointer = Wgsl.Mid(NameStart, At - NameStart);
				if (!Candidate.Pointers.ContainsByPredicate([&Pointer](const FString& P) { return P.Equals(Pointer, ESearchCase::CaseSensitive); }))
				{
					Candidate.Pointers.Add(Pointer);
				}
			}
			int32 PointerLetsByName = 0;
			for (const FString& Pointer : Candidate.Pointers)
			{
				const FString Let = TEXT("let ") + Pointer + PointerForm;
				int32 Lets = 0;
				for (int32 At = Wgsl.Find(Let, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Wgsl.Find(Let, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Let.Len()))
				{
					Lets += At == 0 || !IsIdentifierChar(Wgsl[At - 1]) ? 1 : 0;
				}
				const int32 Derefs = CountExact(Wgsl, TEXT("*(") + Pointer + TEXT(")"));
				if (CountWord(Wgsl, Pointer) != Lets + Derefs)
				{
					return false;
				}
				PointerLetsByName += Lets;
			}
			if (PointerLetsByName != PointerLets || CountWord(Wgsl, Declaration.Name) != 1 + Loads + Lengths + PointerLets)
			{
				return false;
			}
			Candidate.Uses = Loads + Lengths + PointerLets;
			return true;
		}

		static FString WordValue(const FWordType& Type, int32 OffsetWords)
		{
			auto Word = [](int32 Offset)
			{
				return FString::Printf(TEXT("ue_heap_word(r.x, (o + %du))"), Offset);
			};
			FString Raw;
			if (Type.Components == 1)
			{
				Raw = Word(OffsetWords);
			}
			else
			{
				Raw = FString::Printf(TEXT("vec%d<u32>("), Type.Components);
				for (int32 Component = 0; Component < Type.Components; ++Component)
				{
					Raw += (Component > 0 ? TEXT(", ") : TEXT("")) + Word(OffsetWords + Component);
				}
				Raw += TEXT(")");
			}
			return Type.Scalar == TEXT("u32") ? Raw : FString::Printf(TEXT("bitcast<%s>(%s)"), *Type.GetName(), *Raw);
		}

		static FString LoaderPrologue(int32 Slot, int32 StrideWords)
		{
			return FString::Printf(TEXT("  let r = ue_gather_ranges.r[%d];\n  let n = (r.z / %du);\n  let o = (r.y + (min(i, (max(n, 1u) - 1u)) * %du));\n  let ok = (i < n);\n"),
				Slot, StrideWords, StrideWords);
		}

		static FString MakeHelpers(const FCandidate& Candidate, int32 Slot)
		{
			const FElement& Element = Candidate.Element;
			FString Helpers = FString::Printf(TEXT("\nfn ue_gather_len_%d() -> u32 {\n  return (ue_gather_ranges.r[%d].z / %du);\n}\n"), Slot, Slot, Element.StrideWords);
			if (Element.StructName.IsEmpty())
			{
				const FWordType& Type = Element.Members[0].Type;
				Helpers += FString::Printf(TEXT("\nfn ue_gather_ld_%d(i : u32) -> %s {\n%s  return select(%s(), %s, ok);\n}\n"),
					Slot, *Type.GetName(), *LoaderPrologue(Slot, Element.StrideWords), *Type.GetName(), *WordValue(Type, 0));
				return Helpers;
			}
			FString Fields;
			for (int32 Index = 0; Index < Element.Members.Num(); ++Index)
			{
				const FMember& Member = Element.Members[Index];
				const FString Value = FString::Printf(TEXT("select(%s(), %s, ok)"), *Member.Type.GetName(), *WordValue(Member.Type, Member.OffsetWords));
				Fields += (Index > 0 ? TEXT(", ") : TEXT("")) + Value;
				Helpers += FString::Printf(TEXT("\nfn ue_gather_ld_%d_%d(i : u32) -> %s {\n%s  return %s;\n}\n"),
					Slot, Index, *Member.Type.GetName(), *LoaderPrologue(Slot, Element.StrideWords), *Value);
			}
			Helpers += FString::Printf(TEXT("\nfn ue_gather_ld_%d(i : u32) -> %s {\n%s  return %s(%s);\n}\n"),
				Slot, *Element.StructName, *LoaderPrologue(Slot, Element.StrideWords), *Element.StructName, *Fields);
			return Helpers;
		}

		static bool Rewrite(FString& Wgsl, const FCandidate& Candidate, int32 Slot, FString& OutWhy)
		{
			const FGatherDeclaration& Declaration = Candidate.Declaration;
			const FString DeclarationLine = FString::Printf(TEXT("@group(%uu) @binding(%uu) var<storage, read> %s : %s;"), Declaration.Group, Declaration.Binding, *Declaration.Name, *Declaration.Type);
			if (Wgsl.ReplaceInline(*DeclarationLine, TEXT(""), ESearchCase::CaseSensitive) != 1)
			{
				OutWhy = TEXT("a gathered declaration was not found as Tint writes it: ") + DeclarationLine;
				return false;
			}
			const FString Array = Declaration.Name + TEXT(".") + Candidate.Field;
			const FString Length = FString::Printf(TEXT("ue_gather_len_%d()"), Slot);
			Wgsl.ReplaceInline(*(TEXT("arrayLength(&(") + Array + TEXT("))")), *Length, ESearchCase::CaseSensitive);
			Wgsl.ReplaceInline(*(TEXT("arrayLength(&") + Array + TEXT(")")), *Length, ESearchCase::CaseSensitive);

			const FString Access = Array + TEXT("[");
			for (const FString& Pointer : Candidate.Pointers)
			{
				Wgsl.ReplaceInline(*(TEXT("let ") + Pointer + TEXT(" = &(") + Access), *(TEXT("let ") + Pointer + TEXT(" = (") + Access), ESearchCase::CaseSensitive);
				Wgsl.ReplaceInline(*(TEXT("*(") + Pointer + TEXT(")")), *(TEXT("(") + Pointer + TEXT(")")), ESearchCase::CaseSensitive);
			}

			const TArray<FMember>& Members = Candidate.Element.Members;
			for (int32 At = Wgsl.Find(Access, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Wgsl.Find(Access, ESearchCase::CaseSensitive, ESearchDir::FromStart, At))
			{
				if (!IsValueAccess(Wgsl, At))
				{
					At += Access.Len();
					continue;
				}
				int32 Depth = 1;
				int32 End = At + Access.Len();
				for (; End < Wgsl.Len() && Depth > 0; ++End)
				{
					Depth += Wgsl[End] == TEXT('[') ? 1 : (Wgsl[End] == TEXT(']') ? -1 : 0);
				}
				if (Depth != 0)
				{
					OutWhy = TEXT("an unbalanced index of ") + Declaration.Name;
					return false;
				}
				const FString Inner = Wgsl.Mid(At + Access.Len(), End - 1 - At - Access.Len());
				FString Loader = FString::Printf(TEXT("ue_gather_ld_%d"), Slot);
				if (!Candidate.Element.StructName.IsEmpty() && End < Wgsl.Len() && Wgsl[End] == TEXT('.'))
				{
					int32 NameEnd = End + 1;
					while (NameEnd < Wgsl.Len() && IsIdentifierChar(Wgsl[NameEnd]))
					{
						++NameEnd;
					}
					const FString MemberName = Wgsl.Mid(End + 1, NameEnd - End - 1);
					const int32 MemberIndex = Members.IndexOfByPredicate([&MemberName](const FMember& Member) { return Member.Name.Equals(MemberName, ESearchCase::CaseSensitive); });
					if (MemberIndex != INDEX_NONE)
					{
						Loader += FString::Printf(TEXT("_%d"), MemberIndex);
						End = NameEnd;
					}
				}
				const FString Prefix = Loader + TEXT("(u32(");
				Wgsl = Wgsl.Left(At) + Prefix + Inner + TEXT("))") + Wgsl.Mid(End);
				// the index expression may read this array again
				At += Prefix.Len();
			}
			return true;
		}
	}

	int32 GatherReadOnlyStorageBuffers(FString& Wgsl, TArray<FWebShaderBinding>& Table, TConstArrayView<FGatherDeclaration> Declarations, int32 Budget, FString& OutWhy)
	{
		using namespace Gather;
		int32 NumStorage = 0;
		int32 NumUniform = 0;
		uint32 MaxBinding = 0;
		for (const FWebShaderBinding& Entry : Table)
		{
			check(Entry.Group == Table[0].Group);
			NumStorage += Entry.Kind == EWebBindingKind::StorageBuffer ? 1 : 0;
			NumUniform += Entry.Kind == EWebBindingKind::UniformBuffer ? 1 : 0;
			MaxBinding = FMath::Max<uint32>(MaxBinding, Entry.Binding);
		}
		const int32 Excess = NumStorage - Budget;
		if (Excess <= 0 || Table.Num() == 0)
		{
			return 0;
		}

		if (NumUniform + 1 > MaxUniformBuffersPerStage)
		{
			OutWhy = FString::Printf(TEXT("%d storage buffers in one stage (budget %d): no uniform buffer left for the gather ranges (%d of %d used)"), NumStorage, Budget, NumUniform, MaxUniformBuffersPerStage);
			return -1;
		}

		static const TCHAR* const ReservedNames[] = { TEXT("UEGatherWords"), TEXT("UEGatherRanges"), TEXT("ue_heap"), TEXT("ue_gather_") };
		for (const TCHAR* Reserved : ReservedNames)
		{
			if (ContainsIdentifierStartingWith(Wgsl, Reserved))
			{
				OutWhy = FString::Printf(TEXT("the shader declares %s, a name gathering generates"), Reserved);
				return -1;
			}
		}

		TArray<FCandidate> Candidates;
		for (const FGatherDeclaration& Declaration : Declarations)
		{
			const int32 Index = Table.IndexOfByPredicate([&Declaration](const FWebShaderBinding& B) { return B.Group == Declaration.Group && B.Binding == Declaration.Binding; });
			if (Index == INDEX_NONE || Declaration.AddressSpace != TEXT("storage, read"))
			{
				continue;
			}
			const FWebShaderBinding& Entry = Table[Index];
			if (Entry.Kind != EWebBindingKind::StorageBuffer || Entry.BufferKind != EWebBufferKind::ReadOnlyStorage || EnumHasAnyFlags(Entry.Flags, EWebBindingFlags::PackedGlobals))
			{
				continue;
			}
			FCandidate Candidate;
			Candidate.TableIndex = Index;
			Candidate.Declaration = Declaration;
			if (FindCandidate(Wgsl, Declaration, Candidate))
			{
				Candidates.Add(MoveTemp(Candidate));
			}
		}

		// Arrays read through pointer lets go last, then the most used: both cost the most extra loads
		Candidates.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Pointers.IsEmpty() != B.Pointers.IsEmpty() ? A.Pointers.IsEmpty() : A.Uses < B.Uses; });
		// Every heap gathers one more array without changing the binding count, and each heap can hold a distinct GPU buffer, so use as many as qualify
		const int32 MaxHeaps = FMath::Min(MaxGatherHeaps, int32(MAX_uint8) - 1 - int32(MaxBinding));
		if (MaxHeaps < 1)
		{
			OutWhy = FString::Printf(TEXT("%d storage buffers in one stage (budget %d): binding %u leaves no binding slot for a gather heap"), NumStorage, Budget, MaxBinding);
			return -1;
		}

		const int32 NumHeaps = FMath::Clamp(Candidates.Num() - Excess, 1, MaxHeaps);
		const int32 NumGathered = Excess + NumHeaps;
		if (Candidates.Num() < NumGathered)
		{
			OutWhy = FString::Printf(TEXT("%d storage buffers in one stage (budget %d): %d read-only arrays can be gathered, %d are needed"), NumStorage, Budget, Candidates.Num(), Excess + 1);
			return -1;
		}
		Candidates.SetNum(NumGathered);

		FString Gathered = Wgsl;
		const uint32 Group = Table[0].Group;
		FString Helpers = TEXT("\nstruct UEGatherWords {\n  d : array<u32>,\n}\n");
		for (int32 Heap = 0; Heap < NumHeaps; ++Heap)
		{
			Helpers += FString::Printf(TEXT("\n@group(%uu) @binding(%uu) var<storage, read> ue_heap%d : UEGatherWords;\n"), Group, MaxBinding + 1 + Heap, Heap);
		}
		Helpers += FString::Printf(TEXT("\nstruct UEGatherRanges {\n  r : array<vec4<u32>, %d>,\n}\n\n@group(%uu) @binding(%uu) var<uniform> ue_gather_ranges : UEGatherRanges;\n"),
			NumGathered, Group, MaxBinding + 1 + NumHeaps);
		if (NumHeaps == 1)
		{
			Helpers += TEXT("\nfn ue_heap_word(h : u32, a : u32) -> u32 {\n  return ue_heap0.d[a];\n}\n");
		}
		else
		{
			Helpers += TEXT("\nfn ue_heap_word(h : u32, a : u32) -> u32 {\n  var w = 0u;\n  switch (h) {\n");
			for (int32 Heap = 1; Heap < NumHeaps; ++Heap)
			{
				Helpers += FString::Printf(TEXT("    case %du: {\n      w = ue_heap%d.d[a];\n    }\n"), Heap, Heap);
			}
			Helpers += TEXT("    default: {\n      w = ue_heap0.d[a];\n    }\n  }\n  return w;\n}\n");
		}
		for (int32 Slot = 0; Slot < NumGathered; ++Slot)
		{
			if (!Rewrite(Gathered, Candidates[Slot], Slot, OutWhy))
			{
				OutWhy = TEXT("internal error: ") + OutWhy;
				return -1;
			}
			Helpers += MakeHelpers(Candidates[Slot], Slot);
		}
		Wgsl = MoveTemp(Gathered) + Helpers;

		for (int32 Slot = 0; Slot < NumGathered; ++Slot)
		{
			FWebShaderBinding& Entry = Table[Candidates[Slot].TableIndex];
			Entry.Flags |= EWebBindingFlags::Gathered;
			Entry.GatherSlot = uint8(Slot);
		}
		for (int32 Heap = 0; Heap < NumHeaps; ++Heap)
		{
			FWebShaderBinding& Entry = Table.AddDefaulted_GetRef();
			Entry.Group = uint8(Group);
			Entry.Binding = uint8(MaxBinding + 1 + Heap);
			Entry.Kind = EWebBindingKind::StorageBuffer;
			Entry.BufferKind = EWebBufferKind::ReadOnlyStorage;
			Entry.Flags = EWebBindingFlags::GatherHeap;
			Entry.UEIndex = MAX_uint16;
			Entry.GatherSlot = uint8(Heap);
		}
		FWebShaderBinding& Ranges = Table.AddDefaulted_GetRef();
		Ranges.Group = uint8(Group);
		Ranges.Binding = uint8(MaxBinding + 1 + NumHeaps);
		Ranges.Kind = EWebBindingKind::UniformBuffer;
		Ranges.BufferKind = EWebBufferKind::Uniform;
		Ranges.Flags = EWebBindingFlags::GatherRanges;
		Ranges.UEIndex = MAX_uint16;
		Ranges.MinBindingSize = uint32(NumGathered * 16);

		OutWhy = FString::Printf(TEXT("%d storage buffers in one stage (budget %d): %d read-only arrays read through %d gather heap(s); when the arrays bound come from more GPU buffers than heaps, the draw or dispatch is skipped"),
			NumStorage, Budget, NumGathered, NumHeaps);
		return NumGathered;
	}
}
