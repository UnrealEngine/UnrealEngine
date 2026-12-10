// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/List.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Hash/Blake3.h"
#include "Misc/AutomationTest.h"
#include "RHIDefinitions.h"
#include "RHIResources.h"
#include "Serialization/MemoryWriter.h"
#include "Shader.h"
#include "ShaderCore.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterMetadata.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "VertexFactory.h"

// Static uniform buffers can only be declared against a registered slot.
IMPLEMENT_STATIC_UNIFORM_BUFFER_SLOT(LayoutHashTestSlot);
IMPLEMENT_STATIC_UNIFORM_BUFFER_SLOT(LayoutHashTestOtherSlot);

namespace UE::RenderCore::LayoutHashTests
{
	struct FMemberDesc
	{
		const TCHAR* Name = TEXT("");
		const TCHAR* ShaderType = TEXT("");
		int32 FileLine = 1;
		uint32 Offset = 0;
		EUniformBufferBaseType BaseType = UBMT_FLOAT32;
		EShaderPrecisionModifier::Type Precision = EShaderPrecisionModifier::Float;
		uint32 NumRows = 1;
		uint32 NumColumns = 1;
		uint32 NumElements = 0;
		const FShaderParametersMetadata* Struct = nullptr;
	};

	struct FLayoutDesc
	{
		FShaderParametersMetadata::EUseCase UseCase = FShaderParametersMetadata::EUseCase::UniformBuffer;
		EUniformBufferBindingFlags BindingFlags = EUniformBufferBindingFlags::Shader;
		const TCHAR* LayoutName = TEXT("FLayoutHashTestParameters");
		const TCHAR* StructTypeName = TEXT("FLayoutHashTestParameters");
		const TCHAR* ShaderVariableName = TEXT("LayoutHashTest");
		const TCHAR* StaticSlotName = nullptr;
		const ANSICHAR* FileName = "LayoutHashTest.h";
		int32 FileLine = 1;
		uint32 Size = 0;
		FShaderParametersMetadata::EUsageFlags UsageFlags = FShaderParametersMetadata::EUsageFlags::None;
		TArray<FMemberDesc> Members;
	};

	struct FVariant
	{
		FString Name;
		TUniquePtr<FShaderParametersMetadata> Metadata;

		/** Everything the shader compiler receives for the struct. Empty for shader parameter structs, which have no generated declaration. */
		TArray<uint8> CompilerInputs;

		/** Whether the variant differs from the baseline in something compiled shaders depend on. */
		bool bChangesLayout = true;
	};

	/** Variants of one struct that each differ from the first, the baseline, in a single property. */
	struct FFixture
	{
		// Declared first so that the structs the variants nest or reference outlive them.
		TArray<TUniquePtr<FShaderParametersMetadata>> ChildStructs;
		TArray<FVariant> Variants;
	};

	FMemberDesc MakeNumeric(const TCHAR* Name, uint32 Offset, EUniformBufferBaseType BaseType, uint32 NumColumns = 1)
	{
		FMemberDesc Member;
		Member.Name = Name;
		Member.Offset = Offset;
		Member.BaseType = BaseType;
		Member.NumColumns = NumColumns;
		return Member;
	}

	FMemberDesc MakeResource(const TCHAR* Name, uint32 Offset, EUniformBufferBaseType BaseType, const TCHAR* ShaderType, const FShaderParametersMetadata* Struct = nullptr)
	{
		FMemberDesc Member;
		Member.Name = Name;
		Member.Offset = Offset;
		Member.BaseType = BaseType;
		Member.ShaderType = ShaderType;
		Member.Struct = Struct;
		return Member;
	}

	TUniquePtr<FShaderParametersMetadata> MakeMetadata(const FLayoutDesc& Desc)
	{
		TArray<FShaderParametersMetadata::FMember> Members;
		Members.Reserve(Desc.Members.Num());
		for (const FMemberDesc& Member : Desc.Members)
		{
			Members.Emplace(Member.Name, Member.ShaderType, Member.FileLine, Member.Offset, Member.BaseType, Member.Precision, Member.NumRows, Member.NumColumns, Member.NumElements, Member.Struct);
		}

		return MakeUnique<FShaderParametersMetadata>(
			Desc.UseCase,
			Desc.BindingFlags,
			Desc.LayoutName,
			Desc.StructTypeName,
			Desc.ShaderVariableName,
			Desc.StaticSlotName,
			Desc.FileName,
			Desc.FileLine,
			Desc.Size,
			Members,
			/* bForceCompleteInitialization = */ true,
			/* OutLayoutInitializer = */ nullptr,
			Desc.UsageFlags);
	}

	TArray<uint8> SerializeCompilerInputs(const FShaderParametersMetadata& Metadata)
	{
		FShaderResourceTableMap ResourceTableMap;
		TMap<FString, FUniformBufferEntry> UniformBufferMap;
		Metadata.AddResourceTableEntries(ResourceTableMap, UniformBufferMap);
		UniformBufferMap.KeySort(TLess<FString>());

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		for (TPair<FString, FUniformBufferEntry>& Pair : UniformBufferMap)
		{
			Writer << Pair.Key;
			Writer << Pair.Value;
		}
		for (FUniformResourceEntry& Entry : ResourceTableMap.Resources)
		{
			FString MemberName(Entry.UniformBufferMemberName);
			Writer << MemberName;
			Writer << Entry;
		}
		FString Declaration = Metadata.GetUniformBufferDeclaration();
		Writer << Declaration;
		return Bytes;
	}

	const FShaderParametersMetadata* AddChildStruct(FFixture& Fixture, const FLayoutDesc& Desc)
	{
		return Fixture.ChildStructs.Add_GetRef(MakeMetadata(Desc)).Get();
	}

	void AddVariant(FFixture& Fixture, const TCHAR* Name, const FLayoutDesc& Desc, bool bChangesLayout)
	{
		FVariant& Variant = Fixture.Variants.AddDefaulted_GetRef();
		Variant.Name = Name;
		Variant.Metadata = MakeMetadata(Desc);
		Variant.bChangesLayout = bChangesLayout;
		if (Desc.UseCase != FShaderParametersMetadata::EUseCase::ShaderParameterStruct)
		{
			Variant.CompilerInputs = SerializeCompilerInputs(*Variant.Metadata);
		}
	}

	FLayoutDesc MakeParameterStructDesc(const TCHAR* StructTypeName, const FMemberDesc& Member)
	{
		FLayoutDesc Desc;
		Desc.UseCase = FShaderParametersMetadata::EUseCase::ShaderParameterStruct;
		Desc.LayoutName = StructTypeName;
		Desc.StructTypeName = StructTypeName;
		Desc.ShaderVariableName = nullptr;
		Desc.Size = 16;
		Desc.Members.Add(Member);
		return Desc;
	}

	// Indices of the members MakeUniformBufferBaseline adds.
	constexpr int32 ColorIndex = 0;
	constexpr int32 CountIndex = 1;
	constexpr int32 WeightsIndex = 2;
	constexpr int32 TextureIndex = 3;
	constexpr int32 SamplerIndex = 4;
	constexpr int32 NestedIndex = 5;
	constexpr int32 IncludedIndex = 6;

	FLayoutDesc MakeUniformBufferBaseline(const FShaderParametersMetadata* Nested, const FShaderParametersMetadata* Included)
	{
		FLayoutDesc Desc;
		Desc.Size = 176;

		// Color is followed by enough room to grow into a 4x4 matrix, and Weights by enough for a third element.
		Desc.Members.Add(MakeNumeric(TEXT("Color"), 0, UBMT_FLOAT32, 4));
		Desc.Members.Add(MakeNumeric(TEXT("Count"), 64, UBMT_UINT32));
		Desc.Members.Add(MakeNumeric(TEXT("Weights"), 80, UBMT_FLOAT32));
		Desc.Members.Last().NumElements = 2;
		Desc.Members.Add(MakeResource(TEXT("Texture"), 120, UBMT_TEXTURE, TEXT("Texture2D")));
		Desc.Members.Add(MakeResource(TEXT("Sampler"), 128, UBMT_SAMPLER, TEXT("SamplerState")));
		Desc.Members.Add(MakeResource(TEXT("Nested"), 144, UBMT_NESTED_STRUCT, TEXT("FLayoutHashTestNested"), Nested));
		Desc.Members.Add(MakeResource(TEXT("Included"), 160, UBMT_INCLUDED_STRUCT, TEXT("FLayoutHashTestIncluded"), Included));
		return Desc;
	}

	/** A uniform buffer and its variants: the binding model, the names, and each property of its members. */
	FFixture MakeUniformBufferFixture()
	{
		FFixture Fixture;

		const FShaderParametersMetadata* Nested = AddChildStruct(Fixture, MakeParameterStructDesc(TEXT("FLayoutHashTestNested"), MakeNumeric(TEXT("Scale"), 0, UBMT_FLOAT32)));
		const FShaderParametersMetadata* NestedRenamed = AddChildStruct(Fixture, MakeParameterStructDesc(TEXT("FLayoutHashTestNested"), MakeNumeric(TEXT("Gain"), 0, UBMT_FLOAT32)));
		const FShaderParametersMetadata* Included = AddChildStruct(Fixture, MakeParameterStructDesc(TEXT("FLayoutHashTestIncluded"), MakeNumeric(TEXT("Bias"), 0, UBMT_FLOAT32)));
		const FShaderParametersMetadata* IncludedRetyped = AddChildStruct(Fixture, MakeParameterStructDesc(TEXT("FLayoutHashTestIncluded"), MakeNumeric(TEXT("Bias"), 0, UBMT_INT32)));

		const FLayoutDesc Baseline = MakeUniformBufferBaseline(Nested, Included);
		AddVariant(Fixture, TEXT("baseline"), Baseline, false);

		const auto Add = [&Fixture, &Baseline](const TCHAR* Name, TFunctionRef<void(FLayoutDesc&)> Mutate, bool bChangesLayout = true)
		{
			FLayoutDesc Desc = Baseline;
			Mutate(Desc);
			AddVariant(Fixture, Name, Desc, bChangesLayout);
		};

		// The binding model.
		Add(TEXT("static and shader bound"), [](FLayoutDesc& Desc)
		{
			Desc.BindingFlags = EUniformBufferBindingFlags::StaticAndShader;
			Desc.StaticSlotName = TEXT("LayoutHashTestSlot");
		});
		Add(TEXT("static bound"), [](FLayoutDesc& Desc)
		{
			Desc.BindingFlags = EUniformBufferBindingFlags::Static;
			Desc.StaticSlotName = TEXT("LayoutHashTestSlot");
		});
		Add(TEXT("static and shader bound, other slot"), [](FLayoutDesc& Desc)
		{
			Desc.BindingFlags = EUniformBufferBindingFlags::StaticAndShader;
			Desc.StaticSlotName = TEXT("LayoutHashTestOtherSlot");
		});
		Add(TEXT("needs reflected members"), [](FLayoutDesc& Desc) { Desc.UsageFlags = FShaderParametersMetadata::EUsageFlags::NeedsReflectedMembers; });
		Add(TEXT("manually bound by pass"), [](FLayoutDesc& Desc) { Desc.UsageFlags = FShaderParametersMetadata::EUsageFlags::ManuallyBoundByPass; });
		Add(TEXT("bindless accessible"), [](FLayoutDesc& Desc) { Desc.UsageFlags = FShaderParametersMetadata::EUsageFlags::BindlessAccessible; });

		// The struct itself.
		Add(TEXT("layout name"), [](FLayoutDesc& Desc) { Desc.LayoutName = TEXT("FLayoutHashTestRenamedParameters"); });
		Add(TEXT("shader variable name"), [](FLayoutDesc& Desc) { Desc.ShaderVariableName = TEXT("LayoutHashTestRenamed"); });
		Add(TEXT("size"), [](FLayoutDesc& Desc) { Desc.Size = 192; });

		// The members.
		Add(TEXT("member offset"), [](FLayoutDesc& Desc) { Desc.Members[CountIndex].Offset = 68; });
		Add(TEXT("member base type"), [](FLayoutDesc& Desc) { Desc.Members[CountIndex].BaseType = UBMT_INT32; });
		Add(TEXT("member name"), [](FLayoutDesc& Desc) { Desc.Members[ColorIndex].Name = TEXT("Tint"); });
		Add(TEXT("member element count"), [](FLayoutDesc& Desc) { Desc.Members[WeightsIndex].NumElements = 3; });
		Add(TEXT("member precision"), [](FLayoutDesc& Desc) { Desc.Members[ColorIndex].Precision = EShaderPrecisionModifier::Half; });
		Add(TEXT("member rows"), [](FLayoutDesc& Desc) { Desc.Members[ColorIndex].NumRows = 4; });
		Add(TEXT("member columns"), [](FLayoutDesc& Desc) { Desc.Members[ColorIndex].NumColumns = 3; });
		Add(TEXT("resource base type"), [](FLayoutDesc& Desc) { Desc.Members[TextureIndex].BaseType = UBMT_SRV; });
		Add(TEXT("resource shader type"), [](FLayoutDesc& Desc) { Desc.Members[TextureIndex].ShaderType = TEXT("Texture3D"); });
		Add(TEXT("nested struct member"), [NestedRenamed](FLayoutDesc& Desc) { Desc.Members[NestedIndex].Struct = NestedRenamed; });
		Add(TEXT("included struct member"), [IncludedRetyped](FLayoutDesc& Desc) { Desc.Members[IncludedIndex].Struct = IncludedRetyped; });
		Add(TEXT("removed member"), [](FLayoutDesc& Desc) { Desc.Members.RemoveAt(SamplerIndex); });
		Add(TEXT("uniform block"), [](FLayoutDesc& Desc)
		{
			Desc.Members.Add(MakeResource(TEXT("Block"), 176, UBMT_UNIFORM_BLOCK, TEXT("float4, 4")));
			Desc.Size = 192;
		});
		Add(TEXT("uniform block element count"), [](FLayoutDesc& Desc)
		{
			Desc.Members.Add(MakeResource(TEXT("Block"), 176, UBMT_UNIFORM_BLOCK, TEXT("float4, 8")));
			Desc.Size = 192;
		});

		// Where the struct is declared in C++ has no effect on compiled shaders.
		Add(TEXT("file name"), [](FLayoutDesc& Desc) { Desc.FileName = "LayoutHashTestMoved.h"; }, false);
		Add(TEXT("file line"), [](FLayoutDesc& Desc) { Desc.FileLine = 100; }, false);
		Add(TEXT("member file line"), [](FLayoutDesc& Desc) { Desc.Members[ColorIndex].FileLine = 100; }, false);
		Add(TEXT("struct type name"), [](FLayoutDesc& Desc) { Desc.StructTypeName = TEXT("FLayoutHashTestRetypedParameters"); }, false);

		return Fixture;
	}

	/** A shader parameter struct with one resource member, varied over the resource types that uniform buffers cannot hold. */
	FFixture MakeParameterStructFixture()
	{
		FFixture Fixture;

		const FShaderParametersMetadata* UniformBuffer = AddChildStruct(Fixture, MakeUniformBufferBaseline(
			AddChildStruct(Fixture, MakeParameterStructDesc(TEXT("FLayoutHashTestNested"), MakeNumeric(TEXT("Scale"), 0, UBMT_FLOAT32))),
			AddChildStruct(Fixture, MakeParameterStructDesc(TEXT("FLayoutHashTestIncluded"), MakeNumeric(TEXT("Bias"), 0, UBMT_FLOAT32)))));

		const auto Add = [&Fixture](const TCHAR* Name, EUniformBufferBaseType BaseType, const TCHAR* ShaderType, const FShaderParametersMetadata* Struct = nullptr)
		{
			FLayoutDesc Desc = MakeParameterStructDesc(TEXT("FLayoutHashTestPassParameters"), MakeResource(TEXT("Resource"), 0, BaseType, ShaderType, Struct));
			AddVariant(Fixture, Name, Desc, Fixture.Variants.Num() > 0);
		};

		Add(TEXT("baseline"), UBMT_TEXTURE, TEXT("Texture2D"));
		Add(TEXT("srv"), UBMT_SRV, TEXT("Texture2D"));
		Add(TEXT("uav"), UBMT_UAV, TEXT("RWTexture2D"));
		Add(TEXT("uav shader type"), UBMT_UAV, TEXT("RWTexture3D"));
		Add(TEXT("sampler"), UBMT_SAMPLER, TEXT("SamplerState"));
		Add(TEXT("rdg texture"), UBMT_RDG_TEXTURE, TEXT("Texture2D"));
		Add(TEXT("rdg texture srv"), UBMT_RDG_TEXTURE_SRV, TEXT("Texture2D"));
		Add(TEXT("rdg texture non pixel srv"), UBMT_RDG_TEXTURE_NON_PIXEL_SRV, TEXT("Texture2D"));
		Add(TEXT("rdg texture uav"), UBMT_RDG_TEXTURE_UAV, TEXT("RWTexture2D"));
		Add(TEXT("rdg texture access"), UBMT_RDG_TEXTURE_ACCESS, TEXT(""));
		Add(TEXT("rdg buffer srv"), UBMT_RDG_BUFFER_SRV, TEXT("Buffer"));
		Add(TEXT("rdg buffer uav"), UBMT_RDG_BUFFER_UAV, TEXT("RWBuffer"));
		Add(TEXT("rdg buffer access"), UBMT_RDG_BUFFER_ACCESS, TEXT(""));
		Add(TEXT("referenced uniform buffer"), UBMT_REFERENCED_STRUCT, TEXT("FLayoutHashTestParameters"), UniformBuffer);
		Add(TEXT("referenced uniform buffer type"), UBMT_REFERENCED_STRUCT, TEXT("FLayoutHashTestOtherParameters"), UniformBuffer);
		Add(TEXT("rdg uniform buffer"), UBMT_RDG_UNIFORM_BUFFER, TEXT("FLayoutHashTestParameters"), UniformBuffer);

		return Fixture;
	}

	bool HasSameSignature(const FVariant& A, const FVariant& B)
	{
		return A.Metadata->GetLayoutSignature() == B.Metadata->GetLayoutSignature();
	}

	/** Calls Visit for every unordered pair of variants in the fixture. */
	void ForEachPair(const FFixture& Fixture, TFunctionRef<void(const FVariant&, const FVariant&)> Visit)
	{
		for (int32 FirstIndex = 0; FirstIndex < Fixture.Variants.Num(); ++FirstIndex)
		{
			for (int32 SecondIndex = FirstIndex + 1; SecondIndex < Fixture.Variants.Num(); ++SecondIndex)
			{
				Visit(Fixture.Variants[FirstIndex], Fixture.Variants[SecondIndex]);
			}
		}
	}

	void CheckCoverage(FAutomationTestBase& Test, const TCHAR* FixtureName, const FFixture& Fixture)
	{
		const FVariant& Baseline = Fixture.Variants[0];
		for (int32 VariantIndex = 1; VariantIndex < Fixture.Variants.Num(); ++VariantIndex)
		{
			const FVariant& Variant = Fixture.Variants[VariantIndex];
			if (HasSameSignature(Baseline, Variant) == Variant.bChangesLayout)
			{
				Test.AddError(FString::Printf(TEXT("%s: changing '%s' %s the layout signature"),
					FixtureName, *Variant.Name, Variant.bChangesLayout ? TEXT("did not change") : TEXT("changed")));
			}
		}

		ForEachPair(Fixture, [&Test, FixtureName](const FVariant& A, const FVariant& B)
		{
			if (A.bChangesLayout && B.bChangesLayout && HasSameSignature(A, B))
			{
				Test.AddError(FString::Printf(TEXT("%s: '%s' and '%s' have the same layout signature"), FixtureName, *A.Name, *B.Name));
			}
		});
	}

	/** Shaders whose parameter structs differ only in name and size share compile jobs and compiled output, which relies on the structs hashing the same. */
	void CheckParameterStructIdentity(FAutomationTestBase& Test)
	{
		const FMemberDesc Member = MakeResource(TEXT("Resource"), 0, UBMT_TEXTURE, TEXT("Texture2D"));
		FLayoutDesc Renamed = MakeParameterStructDesc(TEXT("FLayoutHashTestOtherPassParameters"), Member);
		Renamed.Size = 32;

		const TUniquePtr<FShaderParametersMetadata> A = MakeMetadata(MakeParameterStructDesc(TEXT("FLayoutHashTestPassParameters"), Member));
		const TUniquePtr<FShaderParametersMetadata> B = MakeMetadata(Renamed);
		Test.TestTrue(TEXT("Parameter struct: the name and size do not change the layout signature"), A->GetLayoutSignature() == B->GetLayoutSignature());
		Test.TestEqual(TEXT("Parameter struct: the name and size do not change the layout hash"), A->GetLayoutHash(), B->GetLayoutHash());
	}

	void CheckLockstep(FAutomationTestBase& Test, const TCHAR* FixtureName, const FFixture& Fixture)
	{
		ForEachPair(Fixture, [&Test, FixtureName](const FVariant& A, const FVariant& B)
		{
			const bool bSameLayoutHash = A.Metadata->GetLayoutHash() == B.Metadata->GetLayoutHash();
			if (HasSameSignature(A, B) != bSameLayoutHash)
			{
				Test.AddError(FString::Printf(TEXT("%s: '%s' and '%s' have %s layout hash but %s layout signature"),
					FixtureName, *A.Name, *B.Name, bSameLayoutHash ? TEXT("the same") : TEXT("a different"), bSameLayoutHash ? TEXT("a different") : TEXT("the same")));
			}
		});
	}

	void CheckRHILayout(FAutomationTestBase& Test, const TCHAR* FixtureName, const FFixture& Fixture)
	{
		int32 NumDifferentPairs = 0;
		ForEachPair(Fixture, [&Test, FixtureName, &NumDifferentPairs](const FVariant& A, const FVariant& B)
		{
			const uint32 HashA = A.Metadata->GetLayout().GetHash();
			const uint32 HashB = B.Metadata->GetLayout().GetHash();
			if (HashA != HashB)
			{
				++NumDifferentPairs;
				if (HasSameSignature(A, B))
				{
					Test.AddError(FString::Printf(TEXT("%s: '%s' and '%s' have RHI layout hashes %u and %u but the same layout signature, so a shader compiled for one is reused for the other"),
						FixtureName, *A.Name, *B.Name, HashA, HashB));
				}
			}
		});
		Test.TestTrue(FString::Printf(TEXT("%s: some variants differ in RHI layout hash"), FixtureName), NumDifferentPairs > 0);
	}

	void CheckCompilerInputs(FAutomationTestBase& Test, const TCHAR* FixtureName, const FFixture& Fixture)
	{
		int32 NumDifferentPairs = 0;
		ForEachPair(Fixture, [&Test, FixtureName, &NumDifferentPairs](const FVariant& A, const FVariant& B)
		{
			if (A.CompilerInputs != B.CompilerInputs)
			{
				++NumDifferentPairs;
				if (HasSameSignature(A, B))
				{
					Test.AddError(FString::Printf(TEXT("%s: the shader compiler receives different inputs for '%s' and '%s' but they have the same layout signature"), FixtureName, *A.Name, *B.Name));
				}
			}
		});
		Test.TestTrue(FString::Printf(TEXT("%s: some variants differ in compiler inputs"), FixtureName), NumDifferentPairs > 0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutHashCoverageTest,
	"System.RenderCore.Shaders.LayoutHash.Coverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLayoutHashCoverageTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::LayoutHashTests;
	CheckCoverage(*this, TEXT("Uniform buffer"), MakeUniformBufferFixture());
	CheckCoverage(*this, TEXT("Parameter struct"), MakeParameterStructFixture());
	CheckParameterStructIdentity(*this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutHashLockstepTest,
	"System.RenderCore.Shaders.LayoutHash.Lockstep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLayoutHashLockstepTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::LayoutHashTests;
	CheckLockstep(*this, TEXT("Uniform buffer"), MakeUniformBufferFixture());
	CheckLockstep(*this, TEXT("Parameter struct"), MakeParameterStructFixture());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutHashRHILayoutTest,
	"System.RenderCore.Shaders.LayoutHash.RHILayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLayoutHashRHILayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::LayoutHashTests;
	CheckRHILayout(*this, TEXT("Uniform buffer"), MakeUniformBufferFixture());
	CheckRHILayout(*this, TEXT("Parameter struct"), MakeParameterStructFixture());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutHashCompilerInputsTest,
	"System.RenderCore.Shaders.LayoutHash.CompilerInputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLayoutHashCompilerInputsTest::RunTest(const FString& Parameters)
{
	using namespace UE::RenderCore::LayoutHashTests;
	CheckCompilerInputs(*this, TEXT("Uniform buffer"), MakeUniformBufferFixture());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutHashRegistryTest,
	"System.RenderCore.Shaders.LayoutHash.Registry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLayoutHashRegistryTest::RunTest(const FString& Parameters)
{
	// Shader map keys identify a uniform buffer by its signature alone, so two registered buffers that share one must be interchangeable to the RHI.
	TMap<FBlake3Hash, const FShaderParametersMetadata*> StructsBySignature;
	for (TLinkedList<FShaderParametersMetadata*>::TIterator It(FShaderParametersMetadata::GetStructList()); It; It.Next())
	{
		const FShaderParametersMetadata* Struct = *It;
		if (!Struct->IsLayoutInitialized())
		{
			continue;
		}

		const FShaderParametersMetadata*& Existing = StructsBySignature.FindOrAdd(Struct->GetLayoutSignature());
		if (Existing == nullptr)
		{
			Existing = Struct;
		}
		else if (Existing->GetLayout().GetHash() != Struct->GetLayout().GetHash())
		{
			AddError(FString::Printf(TEXT("Uniform buffers %s and %s have the same layout signature but RHI layout hashes %u and %u"),
				Existing->GetStructTypeName(), Struct->GetStructTypeName(), Existing->GetLayout().GetHash(), Struct->GetLayout().GetHash()));
		}
	}

	TestTrue(TEXT("Registered uniform buffers were checked"), StructsBySignature.Num() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutHashKeyedStructKindsTest,
	"System.RenderCore.Shaders.LayoutHash.KeyedStructKinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLayoutHashKeyedStructKindsTest::RunTest(const FString& Parameters)
{
	// HashLayout chooses what to hash by use case, which is only right while shader keys take root parameters from shader
	// parameter structs and referenced uniform buffers from compile-time uniform buffers, never from data driven ones.
	int32 NumStructsChecked = 0;
	const auto CheckReferencedUniformBuffers = [this, &NumStructsChecked](const TCHAR* TypeName, const TSet<const FShaderParametersMetadata*>& UniformBuffers)
	{
		for (const FShaderParametersMetadata* UniformBuffer : UniformBuffers)
		{
			++NumStructsChecked;
			if (UniformBuffer->GetUseCase() != FShaderParametersMetadata::EUseCase::UniformBuffer)
			{
				AddError(FString::Printf(TEXT("%s references %s, which is not a compile-time uniform buffer"), TypeName, UniformBuffer->GetStructTypeName()));
			}
		}
	};

	for (TLinkedList<FShaderType*>::TIterator It(FShaderType::GetTypeList()); It; It.Next())
	{
		const FShaderType* ShaderType = *It;
		CheckReferencedUniformBuffers(ShaderType->GetName(), ShaderType->GetReferencedUniformBuffers());

		if (const FShaderParametersMetadata* RootParameters = ShaderType->GetRootParametersMetadata())
		{
			++NumStructsChecked;
			if (RootParameters->GetUseCase() != FShaderParametersMetadata::EUseCase::ShaderParameterStruct)
			{
				AddError(FString::Printf(TEXT("%s has root parameters %s, which is not a shader parameter struct"), ShaderType->GetName(), RootParameters->GetStructTypeName()));
			}
		}
	}

	for (TLinkedList<FVertexFactoryType*>::TIterator It(FVertexFactoryType::GetTypeList()); It; It.Next())
	{
		const FVertexFactoryType* VertexFactoryType = *It;
		CheckReferencedUniformBuffers(VertexFactoryType->GetName(), VertexFactoryType->GetReferencedUniformBuffers());
	}

	TestTrue(TEXT("Shader and vertex factory types were checked"), NumStructsChecked > 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
