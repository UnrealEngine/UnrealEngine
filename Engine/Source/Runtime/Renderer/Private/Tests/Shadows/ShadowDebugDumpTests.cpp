// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SceneView.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterMetadata.h"
#include "Shadows/ShadowDebugDump.h"

#if UE_SHADOW_DEBUG_DUMP

// Every member kind the dumper walks that the view uniform buffer lacks: nested and nested-array structs, native arrays, resource slots.
BEGIN_SHADER_PARAMETER_STRUCT(FShadowDumpTestNestedParameters, )
	SHADER_PARAMETER(FVector2f, Pair)
	SHADER_PARAMETER(int32, Count)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FShadowDumpTestParameters, )
	SHADER_PARAMETER(FMatrix44f, Matrix)
	SHADER_PARAMETER(FVector3f, Vector)
	SHADER_PARAMETER(uint32, Flags)
	SHADER_PARAMETER_ARRAY(FVector4f, Vectors, [3])
	SHADER_PARAMETER_ARRAY(FUintVector4, Ids, [2])
	SHADER_PARAMETER_STRUCT(FShadowDumpTestNestedParameters, Nested)
	SHADER_PARAMETER_STRUCT_ARRAY(FShadowDumpTestNestedParameters, NestedArray, [2])
	SHADER_PARAMETER_TEXTURE(Texture2D, Texture)
	SHADER_PARAMETER_TEXTURE_ARRAY(Texture2D, Textures, [2])
	SHADER_PARAMETER_SAMPLER(SamplerState, Sampler)
END_SHADER_PARAMETER_STRUCT()

namespace UE::Shadow::Test
{
	/**
	 * The oracle: for every 4-byte word of the struct, the dump line it must change (empty for padding) and whether it holds a value
	 * (rather than half of a resource pointer), from the engine's layout accessors (member offsets, GetMemberSize, nested struct sizes)
	 * rather than the dumper's own traversal.
	 */
	static void GatherWordOwners(const FShaderParametersMetadata& Metadata, uint32 BaseOffset, const FString& Prefix, TArray<FString>& OutWordOwners, TBitArray<>& OutValueWords)
	{
		for (const FShaderParametersMetadata::FMember& Member : Metadata.GetMembers())
		{
			const FString Name = Prefix + Member.GetName();
			const uint32 Offset = BaseOffset + Member.GetOffset();
			const uint32 NumElements = FMath::Max(Member.GetNumElements(), 1u);
			if (Member.IsVariableNativeType())
			{
				const uint32 ElementStride = Member.GetMemberSize() / NumElements;
				for (uint32 Element = 0; Element < NumElements; ++Element)
				{
					for (uint32 Component = 0; Component < Member.GetNumRows() * Member.GetNumColumns(); ++Component)
					{
						OutWordOwners[(Offset + Element * ElementStride) / 4 + Component] = Name;
						OutValueWords[(Offset + Element * ElementStride) / 4 + Component] = true;
					}
				}
			}
			else if (const FShaderParametersMetadata* Nested = Member.GetStructMetadata())
			{
				for (uint32 Element = 0; Element < NumElements; ++Element)
				{
					const FString ElementPrefix = Member.GetNumElements() > 0 ? FString::Printf(TEXT("%s[%u]."), *Name, Element) : Name + TEXT(".");
					GatherWordOwners(*Nested, Offset + Element * Nested->GetSize(), ElementPrefix, OutWordOwners, OutValueWords);
				}
			}
			else
			{
				// A resource slot is a pointer; either of its words makes it non-null.
				for (uint32 Word = 0; Word < NumElements * uint32(sizeof(void*)) / 4; ++Word)
				{
					OutWordOwners[Offset / 4 + Word] = Name;
				}
			}
		}
	}

	static void DumpLines(const FShaderParametersMetadata& Metadata, const TArray<uint8>& Data, TArray<FString>& OutLines)
	{
		FString Dump;
		Debug::AppendParameterFields(Dump, Metadata, Data.GetData(), FString());
		Dump.ParseIntoArrayLines(OutLines);
	}

	/**
	 * Sets every word of a zeroed struct in turn: a word of a member must change exactly the line of that member, a padding word nothing,
	 * and every member line must be reached. A value word is then moved to the next float, which a dump that rounds would print the same.
	 * Returns the number of words checked.
	 */
	static int32 CheckFieldCoverage(FAutomationTestBase& Test, const FShaderParametersMetadata& Metadata)
	{
		TArray<FString> WordOwners;
		WordOwners.SetNum(Metadata.GetSize() / 4);
		TBitArray<> ValueWords(false, WordOwners.Num());
		GatherWordOwners(Metadata, 0, FString(), WordOwners, ValueWords);

		TArray<uint8> Base;
		Base.SetNumZeroed(Metadata.GetSize());
		TArray<FString> BaseLines;
		DumpLines(Metadata, Base, BaseLines);
		TArray<FString> RepeatedLines;
		DumpLines(Metadata, Base, RepeatedLines);
		Test.TestEqual(FString::Printf(TEXT("%s: the dump of the same data is identical"), Metadata.GetStructTypeName()), RepeatedLines, BaseLines);

		TSet<FString> ReachedLines;
		TArray<uint8> Changed;
		TArray<FString> ChangedLines;
		TArray<FString> NextLines;
		int32 NumErrors = 0;
		for (int32 Word = 0; Word < WordOwners.Num(); ++Word)
		{
			Changed = Base;
			// 1.0f as bits: a non-zero integer, a non-zero float, and a non-null half of a pointer.
			reinterpret_cast<uint32*>(Changed.GetData())[Word] = 0x3F800000u;
			DumpLines(Metadata, Changed, ChangedLines);

			int32 NumDifferent = 0;
			int32 DifferentIndex = INDEX_NONE;
			FString DifferentLine;
			for (int32 Index = 0; Index < FMath::Min(BaseLines.Num(), ChangedLines.Num()); ++Index)
			{
				if (!BaseLines[Index].Equals(ChangedLines[Index], ESearchCase::CaseSensitive))
				{
					++NumDifferent;
					DifferentIndex = Index;
					DifferentLine = ChangedLines[Index];
				}
			}

			const FString& Owner = WordOwners[Word];
			const bool bExpected = ChangedLines.Num() == BaseLines.Num()
				&& (Owner.IsEmpty() ? NumDifferent == 0 : NumDifferent == 1 && DifferentLine.StartsWith(Owner + TEXT(" ="), ESearchCase::CaseSensitive));
			if (!bExpected && ++NumErrors <= 20)
			{
				Test.AddError(FString::Printf(TEXT("%s word %d (%s): changing it changes %d dump lines%s."), Metadata.GetStructTypeName(), Word,
					Owner.IsEmpty() ? TEXT("padding") : *Owner, NumDifferent, NumDifferent > 0 ? *FString::Printf(TEXT(", last: %s"), *DifferentLine) : TEXT("")));
			}
			if (bExpected && ValueWords[Word])
			{
				// The next float above 1.0f: as a float, an integer and an unsigned integer it differs in the last bit only.
				reinterpret_cast<uint32*>(Changed.GetData())[Word] = 0x3F800001u;
				DumpLines(Metadata, Changed, NextLines);
				int32 NumNextDifferent = 0;
				for (int32 Index = 0; Index < FMath::Min(ChangedLines.Num(), NextLines.Num()); ++Index)
				{
					NumNextDifferent += ChangedLines[Index].Equals(NextLines[Index], ESearchCase::CaseSensitive) ? 0 : 1;
				}
				const bool bNextExpected = NextLines.Num() == ChangedLines.Num() && NumNextDifferent == 1
					&& !NextLines[DifferentIndex].Equals(ChangedLines[DifferentIndex], ESearchCase::CaseSensitive);
				if (!bNextExpected && ++NumErrors <= 20)
				{
					Test.AddError(FString::Printf(TEXT("%s word %d (%s): moving 1.0 to the next float changes %d dump lines instead of 1 (0 means the dump rounds it away): %s."), Metadata.GetStructTypeName(),
						Word, *Owner, NumNextDifferent, *DifferentLine));
				}
			}
			if (NumDifferent == 1)
			{
				FString Name;
				DifferentLine.Split(TEXT(" ="), &Name, nullptr);
				ReachedLines.Add(Name);
			}
		}

		for (const FString& Line : BaseLines)
		{
			FString Name;
			// zach-lint: allow lookup-in-loop one pass over a few hundred lines
			if (Line.Split(TEXT(" ="), &Name, nullptr) && !ReachedLines.Contains(Name) && ++NumErrors <= 20)
			{
				Test.AddError(FString::Printf(TEXT("%s: no word of the struct changes the dump line %s."), Metadata.GetStructTypeName(), *Line));
			}
		}

		Test.TestEqual(FString::Printf(TEXT("%s: words whose dump lines are wrong"), Metadata.GetStructTypeName()), NumErrors, 0);
		return WordOwners.Num();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShadowDumpParameterFieldCoverageTest,
	"System.Renderer.Shadow.Dump.ParameterFieldCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * The view uniform buffer dump is what S1 diffs per shadow type: every value of the struct must reach exactly the line of its own member,
 * or a raster view that differs from the snapshot in that value would pass the parity diff. The test struct covers the member kinds the
 * view uniform buffer does not have.
 */
bool FShadowDumpParameterFieldCoverageTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow::Test;

	const int32 NumTestWords = CheckFieldCoverage(*this, *FShadowDumpTestParameters::FTypeInfo::GetStructMetadata());
	const int32 NumViewWords = CheckFieldCoverage(*this, *FViewUniformShaderParameters::FTypeInfo::GetStructMetadata());
	AddInfo(FString::Printf(TEXT("%d test struct words, %d view uniform buffer words."), NumTestWords, NumViewWords));
	return !HasAnyErrors();
}

#endif // UE_SHADOW_DEBUG_DUMP
#endif // WITH_DEV_AUTOMATION_TESTS
