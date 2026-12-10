// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/IConsoleManager.h"
#include "NiagaraGPUSortInfo.h"
#include "NiagaraRenderer.h"
#include "Tests/NiagaraRendererTestUtils.h"

namespace NiagaraRendererSortCullTestLocal
{
	using NiagaraRendererTestUtils::FTestParticleData;

	static const FName AttrNamePosition(TEXT("Position"));
	static const FName AttrNameCustomKey(TEXT("CustomKey"));
	static const FName AttrNameHalfKey(TEXT("HalfKey"));
	static const FName AttrNameVisTag(TEXT("VisTag"));
	static const FName AttrNameMeshIndex(TEXT("MeshIndex"));

	static constexpr int32 NumParticles = 8;

	// Positions are chosen so that view depth and view distance give different orders: particle 1 is the
	// nearest along the view axis but the furthest from the view origin.
	static const FVector3f Positions[NumParticles] =
	{
		FVector3f(5.0f, 0.0f, 0.0f),
		FVector3f(1.0f, 10.0f, 0.0f),
		FVector3f(7.0f, 0.0f, 0.0f),
		FVector3f(3.0f, 0.0f, 1.0f),
		FVector3f(8.0f, 0.0f, 0.0f),
		FVector3f(2.0f, 0.0f, 0.0f),
		FVector3f(6.0f, 0.0f, 0.0f),
		FVector3f(4.0f, 1.0f, 0.0f),
	};

	// Distinct keys, including negative ones, all exactly representable as half precision.
	static const float CustomKeys[NumParticles] = { 0.5f, -2.0f, 3.0f, 1.0f, -1.0f, 2.5f, 0.0f, 4.0f };
	static const int32 VisTags[NumParticles] = { 1, 0, 1, 1, 0, 1, 1, 0 };
	static const int32 MeshIndices[NumParticles] = { 0, 2, 2, 1, 2, 0, 2, 2 };

	// Expected orders, worked out by hand from the values above. Depth and distance sorts draw far to near.
	static const TArray<int32> ExpectedViewDepth = { 4, 2, 6, 0, 7, 3, 5, 1 };
	static const TArray<int32> ExpectedViewDistance = { 1, 4, 2, 6, 0, 7, 3, 5 };
	static const TArray<int32> ExpectedCustomAscending = { 1, 4, 6, 0, 3, 5, 2, 7 };
	static const TArray<int32> ExpectedCustomDescending = { 7, 2, 5, 3, 0, 6, 4, 1 };
	// Custom ascending restricted to VisTag == 1.
	static const TArray<int32> ExpectedCustomAscendingVisible = { 6, 0, 3, 5, 2 };
	// Unsorted culling keeps the surviving particles in buffer order.
	static const TArray<int32> ExpectedCulledVisible = { 0, 2, 3, 5, 6 };
	// Mesh index 2 and VisTag == 1.
	static const TArray<int32> ExpectedCulledVisibleMesh2 = { 2, 6 };

	// Float component 0 holds Position.X, so reading the half key's component as a float gives a different order.
	static TUniquePtr<FTestParticleData> MakeParticles()
	{
		const FNiagaraVariableBase Variables[] =
		{
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), AttrNamePosition),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), AttrNameVisTag),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameCustomKey),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetHalfDef(), AttrNameHalfKey),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), AttrNameMeshIndex),
		};
		TUniquePtr<FTestParticleData> Particles = MakeUnique<FTestParticleData>(Variables, NumParticles);
		for (int32 i = 0; i < NumParticles; ++i)
		{
			Particles->SetFloat(AttrNamePosition, 0, i, Positions[i].X);
			Particles->SetFloat(AttrNamePosition, 1, i, Positions[i].Y);
			Particles->SetFloat(AttrNamePosition, 2, i, Positions[i].Z);
			Particles->SetFloat(AttrNameCustomKey, 0, i, CustomKeys[i]);
			Particles->SetHalf(AttrNameHalfKey, 0, i, CustomKeys[i]);
			Particles->SetInt32(AttrNameVisTag, 0, i, VisTags[i]);
			Particles->SetInt32(AttrNameMeshIndex, 0, i, MeshIndices[i]);
		}
		return Particles;
	}

	static FNiagaraGPUSortInfo MakeSortInfo(ENiagaraSortMode SortMode, int32 SortAttributeOffset)
	{
		FNiagaraGPUSortInfo SortInfo;
		SortInfo.ParticleCount = NumParticles;
		SortInfo.SortMode = SortMode;
		SortInfo.SortAttributeOffset = SortAttributeOffset;
		SortInfo.ViewOrigin = FVector::ZeroVector;
		SortInfo.ViewDirection = FVector(1.0, 0.0, 0.0);
		return SortInfo;
	}

	/** Runs SortAndCullIndices into a local index array; the allocation is the only output channel it uses. */
	static TArray<int32> SortAndCull(const FNiagaraGPUSortInfo& SortInfo, const FNiagaraDataBuffer& Buffer, int32& OutCount)
	{
		// One spare slot past the end detects writes beyond the particle count.
		constexpr int32 Sentinel = 0x7eadbeef;
		TArray<int32> Indices;
		Indices.Init(Sentinel, NumParticles + 1);

		FGlobalDynamicReadBuffer::FAllocation Allocation;
		Allocation.Buffer = reinterpret_cast<uint8*>(Indices.GetData());
		OutCount = FNiagaraRenderer::SortAndCullIndices(SortInfo, Buffer, Allocation);

		if (Indices[NumParticles] != Sentinel)
		{
			OutCount = INDEX_NONE;
		}
		Indices.SetNum(FMath::Clamp(OutCount, 0, NumParticles));
		return Indices;
	}

	static FString JoinIndices(const TArray<int32>& Indices)
	{
		return FString::JoinBy(Indices, TEXT(","), [](int32 Index) { return FString::FromInt(Index); });
	}
}

BEGIN_DEFINE_SPEC(FNiagaraRendererSortCullSpec, "Niagara.Runtime.Renderers.SortCull", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<NiagaraRendererTestUtils::FTestParticleData> Particles;
	IConsoleVariable* RadixThresholdCVar = nullptr;
	int32 SavedRadixThreshold = 0;
	EConsoleVariableFlags SavedRadixSetBy = ECVF_SetByConstructor;

	void ExpectOrder(const FString& What, const FNiagaraGPUSortInfo& SortInfo, const TArray<int32>& Expected)
	{
		int32 Count = 0;
		const TArray<int32> Actual = NiagaraRendererSortCullTestLocal::SortAndCull(SortInfo, Particles->GetBuffer(), Count);
		TestEqual(FString::Printf(TEXT("%s: returned count matches survivors and the particle-count boundary is intact"), *What), Count, Expected.Num());
		TestEqual(FString::Printf(TEXT("%s: index order"), *What), NiagaraRendererSortCullTestLocal::JoinIndices(Actual), NiagaraRendererSortCullTestLocal::JoinIndices(Expected));
	}

	void DefineSortCases(int32 RadixThreshold, const TCHAR* PathName);
END_DEFINE_SPEC(FNiagaraRendererSortCullSpec)

void FNiagaraRendererSortCullSpec::DefineSortCases(int32 RadixThreshold, const TCHAR* PathName)
{
	using namespace NiagaraRendererSortCullTestLocal;

	Describe(FString::Printf(TEXT("%s"), PathName), [this, RadixThreshold]()
	{
		BeforeEach([this, RadixThreshold]()
		{
			RadixThresholdCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Niagara.RadixSortThreshold"));
			if (TestNotNull(TEXT("Niagara.RadixSortThreshold exists, so the sort path can be forced"), RadixThresholdCVar))
			{
				SavedRadixThreshold = RadixThresholdCVar->GetInt();
				SavedRadixSetBy = EConsoleVariableFlags(RadixThresholdCVar->GetFlags() & ECVF_SetByMask);
				RadixThresholdCVar->Set(RadixThreshold, ECVF_SetByConsole);
				TestEqual(TEXT("The requested sort path is forced"), RadixThresholdCVar->GetInt(), RadixThreshold);
			}
			Particles = MakeParticles();
		});

		AfterEach([this]()
		{
			if (RadixThresholdCVar)
			{
				if (SavedRadixSetBy == ECVF_SetByConsole)
				{
					RadixThresholdCVar->Set(SavedRadixThreshold, ECVF_SetByConsole);
				}
				else
				{
					RadixThresholdCVar->Unset(ECVF_SetByConsole);
				}
				TestEqual(TEXT("The radix threshold is restored"), RadixThresholdCVar->GetInt(), SavedRadixThreshold);
				TestEqual(TEXT("The radix priority is restored"), int32(RadixThresholdCVar->GetFlags() & ECVF_SetByMask), int32(SavedRadixSetBy));
				RadixThresholdCVar = nullptr;
			}
			Particles.Reset();
		});

		It("orders particles far to near by depth along the view direction (ViewDepth)", [this]()
		{
			ExpectOrder(TEXT("ViewDepth"), MakeSortInfo(ENiagaraSortMode::ViewDepth, Particles->GetFloatStart(AttrNamePosition)), ExpectedViewDepth);
		});

		It("orders particles far to near by distance from the view origin (ViewDistance)", [this]()
		{
			ExpectOrder(TEXT("ViewDistance"), MakeSortInfo(ENiagaraSortMode::ViewDistance, Particles->GetFloatStart(AttrNamePosition)), ExpectedViewDistance);
		});

		It("orders particles by increasing custom key, negative keys first (CustomAscending)", [this]()
		{
			ExpectOrder(TEXT("CustomAscending"), MakeSortInfo(ENiagaraSortMode::CustomAscending, Particles->GetFloatStart(AttrNameCustomKey)), ExpectedCustomAscending);
		});

		It("orders particles by decreasing custom key (CustomDecending)", [this]()
		{
			ExpectOrder(TEXT("CustomDecending"), MakeSortInfo(ENiagaraSortMode::CustomDecending, Particles->GetFloatStart(AttrNameCustomKey)), ExpectedCustomDescending);
		});

		It("reads a half precision custom key when the offset carries the half flag", [this]()
		{
			const int32 HalfOffset = Particles->GetHalfStart(AttrNameHalfKey) | (1 << 31);
			ExpectOrder(TEXT("CustomAscending on half key"), MakeSortInfo(ENiagaraSortMode::CustomAscending, HalfOffset), ExpectedCustomAscending);
			ExpectOrder(TEXT("CustomDecending on half key"), MakeSortInfo(ENiagaraSortMode::CustomDecending, HalfOffset), ExpectedCustomDescending);
		});

		It("removes particles whose visibility tag differs from the renderer's before sorting the rest", [this]()
		{
			FNiagaraGPUSortInfo SortInfo = MakeSortInfo(ENiagaraSortMode::CustomAscending, Particles->GetFloatStart(AttrNameCustomKey));
			SortInfo.bEnableCulling = true;
			SortInfo.RendererVisTagAttributeOffset = Particles->GetInt32Start(AttrNameVisTag);
			SortInfo.RendererVisibility = 1;
			ExpectOrder(TEXT("CustomAscending culled by VisTag == 1"), SortInfo, ExpectedCustomAscendingVisible);
		});
	});
}

void FNiagaraRendererSortCullSpec::Define()
{
	using namespace NiagaraRendererSortCullTestLocal;

	// A threshold of -1 disables the radix sort; 0 makes every non-empty sort use it.
	DefineSortCases(-1, TEXT("Comparison sort path"));
	DefineSortCases(0, TEXT("Radix sort path"));

	Describe("Culling without sorting", [this]()
	{
		BeforeEach([this]()
		{
			Particles = MakeParticles();
		});

		AfterEach([this]()
		{
			Particles.Reset();
		});

		It("keeps only particles whose visibility tag matches, in buffer order", [this]()
		{
			FNiagaraGPUSortInfo SortInfo = MakeSortInfo(ENiagaraSortMode::None, INDEX_NONE);
			SortInfo.bEnableCulling = true;
			SortInfo.RendererVisTagAttributeOffset = Particles->GetInt32Start(AttrNameVisTag);
			SortInfo.RendererVisibility = 1;
			ExpectOrder(TEXT("Cull VisTag == 1"), SortInfo, ExpectedCulledVisible);

			SortInfo.RendererVisibility = 7;
			ExpectOrder(TEXT("Cull VisTag == 7 (no match)"), SortInfo, TArray<int32>());
		});

		It("also requires the mesh index to match when a mesh index attribute is bound", [this]()
		{
			FNiagaraGPUSortInfo SortInfo = MakeSortInfo(ENiagaraSortMode::None, INDEX_NONE);
			SortInfo.bEnableCulling = true;
			SortInfo.RendererVisTagAttributeOffset = Particles->GetInt32Start(AttrNameVisTag);
			SortInfo.RendererVisibility = 1;
			SortInfo.MeshIndexAttributeOffset = Particles->GetInt32Start(AttrNameMeshIndex);
			SortInfo.MeshIndex = 2;
			ExpectOrder(TEXT("Cull VisTag == 1 and MeshIndex == 2"), SortInfo, ExpectedCulledVisibleMesh2);
		});

		It("keeps every particle when culling is enabled but no tag attribute is bound", [this]()
		{
			FNiagaraGPUSortInfo SortInfo = MakeSortInfo(ENiagaraSortMode::None, INDEX_NONE);
			SortInfo.bEnableCulling = true;
			ExpectOrder(TEXT("Cull with no bound tags"), SortInfo, TArray<int32>({ 0, 1, 2, 3, 4, 5, 6, 7 }));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
