// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "MassNetFragments.h"
#include "MassNetProfile.h"
#include "MassNetProfileBuilder.h"
#include "MassNetProxy.h"
#include "MassNetReplicatedOnceTestTypes.h"
#include "MassNetTypes.h"
#include "MassIrisReplicationSettings.h"
#include "StructUtils/InstancedStruct.h"

#define LOCTEXT_NAMESPACE "MassIrisReplicationTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassNetProfileBuilderTest
{

//-----------------------------------------------------------------------------
// FMassNetProfileBuilder::ScanFragment
//-----------------------------------------------------------------------------

struct FScan_PODProperty : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FTestFragment_Int::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("FTestFragment_Int's UPROPERTY int32 is expected to be picked up", Desc.Properties.Num(), 1);
		AITEST_NULL("FTestFragment_Int has no custom serializer registered", Desc.Serializer);
		AITEST_EQUAL("TotalFieldSize is expected to match sizeof(int32)", static_cast<int32>(Desc.TotalFieldSize), static_cast<int32>(sizeof(int32)));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScan_PODProperty, "System.Mass.IrisReplication.ProfileBuilder.ScanFragment.PODProperty");


struct FScan_NoUProperty : FAITestBase
{
	virtual bool InstantTest() override
	{
		// FTestFragment_Float has a bare `float Value` field (no UPROPERTY annotation) so reflection
		// yields zero FProperty entries.
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FTestFragment_Float::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("A fragment with no UPROPERTYs is expected to produce zero replicated fields", Desc.Properties.Num(), 0);
		AITEST_EQUAL("Empty property set is expected to produce zero TotalFieldSize", static_cast<int32>(Desc.TotalFieldSize), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScan_NoUProperty, "System.Mass.IrisReplication.ProfileBuilder.ScanFragment.NoUProperty");


struct FScan_NonPODExcluded : FAITestBase
{
	virtual bool InstantTest() override
	{
		// FTestFragment_Array carries a UPROPERTY TArray<int32> - non-POD, expected to be filtered
		// out (with a Warning) by the profile builder.
		GetTestRunner().AddExpectedErrorPlain(TEXT("is NOT plain-old-data"), EAutomationExpectedErrorFlags::Contains, 1);

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FTestFragment_Array::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("Non-POD UPROPERTY (TArray<int32>) is expected to be excluded", Desc.Properties.Num(), 0);
		AITEST_EQUAL("All-excluded fragment is expected to produce zero TotalFieldSize", static_cast<int32>(Desc.TotalFieldSize), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScan_NonPODExcluded, "System.Mass.IrisReplication.ProfileBuilder.ScanFragment.NonPODExcluded");


struct FScan_LargeFixedArray : FAITestBase
{
	virtual bool InstantTest() override
	{
		// FTestFragment_Large carries a UPROPERTY uint8 Value[64] - a C-style fixed array of POD,
		// expected to be picked up at exactly 64 bytes.
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FTestFragment_Large::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("FTestFragment_Large's fixed-array UPROPERTY is expected to be picked up", Desc.Properties.Num(), 1);
		AITEST_EQUAL("TotalFieldSize for uint8[64] is expected to be 64", static_cast<int32>(Desc.TotalFieldSize), 64);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScan_LargeFixedArray, "System.Mass.IrisReplication.ProfileBuilder.ScanFragment.LargeFixedArray");


//-----------------------------------------------------------------------------
// FMassNetProfileBuilder::ComputeSchemaId
//-----------------------------------------------------------------------------

namespace SchemaIdHelpers
{
	FMassNetFragmentFieldDesc MakeDesc(const UScriptStruct* Type)
	{
		return FMassNetProfileBuilder::ScanFragment(*Type, FMassNetResolvedExclusions());
	}
}

struct FSchemaId_EmptyIsInvalid : FAITestBase
{
	virtual bool InstantTest() override
	{
		const TArray<FMassNetFragmentFieldDesc> Empty;
		const FMassNetSchemaId Id = FMassNetProfileBuilder::ComputeSchemaId(Empty);

		AITEST_EQUAL("Empty fragment set is expected to map to InvalidMassNetSchemaId", Id, InvalidMassNetSchemaId);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSchemaId_EmptyIsInvalid, "System.Mass.IrisReplication.ProfileBuilder.SchemaId.EmptyIsInvalid");


struct FSchemaId_Deterministic : FAITestBase
{
	virtual bool InstantTest() override
	{
		TArray<FMassNetFragmentFieldDesc> Fragments;
		Fragments.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Int::StaticStruct()));
		Fragments.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Large::StaticStruct()));

		const FMassNetSchemaId IdA = FMassNetProfileBuilder::ComputeSchemaId(Fragments);
		const FMassNetSchemaId IdB = FMassNetProfileBuilder::ComputeSchemaId(Fragments);

		AITEST_NOT_EQUAL("Non-empty fragment set is expected to map to a valid SchemaId", IdA, InvalidMassNetSchemaId);
		AITEST_EQUAL("ComputeSchemaId is expected to be deterministic across repeated calls", IdA, IdB);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSchemaId_Deterministic, "System.Mass.IrisReplication.ProfileBuilder.SchemaId.Deterministic");


struct FSchemaId_OrderInvariant : FAITestBase
{
	virtual bool InstantTest() override
	{
		TArray<FMassNetFragmentFieldDesc> FragmentsAB;
		FragmentsAB.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Int::StaticStruct()));
		FragmentsAB.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Large::StaticStruct()));

		TArray<FMassNetFragmentFieldDesc> FragmentsBA;
		FragmentsBA.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Large::StaticStruct()));
		FragmentsBA.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Int::StaticStruct()));

		const FMassNetSchemaId IdAB = FMassNetProfileBuilder::ComputeSchemaId(FragmentsAB);
		const FMassNetSchemaId IdBA = FMassNetProfileBuilder::ComputeSchemaId(FragmentsBA);

		AITEST_EQUAL("ComputeSchemaId is expected to sort by fragment name and be order-invariant", IdAB, IdBA);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSchemaId_OrderInvariant, "System.Mass.IrisReplication.ProfileBuilder.SchemaId.OrderInvariant");


struct FSchemaId_DistinguishesFragmentSets : FAITestBase
{
	virtual bool InstantTest() override
	{
		TArray<FMassNetFragmentFieldDesc> JustInt;
		JustInt.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Int::StaticStruct()));

		TArray<FMassNetFragmentFieldDesc> IntPlusLarge = JustInt;
		IntPlusLarge.Add(SchemaIdHelpers::MakeDesc(FTestFragment_Large::StaticStruct()));

		const FMassNetSchemaId IdSmall = FMassNetProfileBuilder::ComputeSchemaId(JustInt);
		const FMassNetSchemaId IdBig   = FMassNetProfileBuilder::ComputeSchemaId(IntPlusLarge);

		AITEST_NOT_EQUAL("Distinct fragment sets are expected to produce distinct SchemaIds", IdSmall, IdBig);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSchemaId_DistinguishesFragmentSets, "System.Mass.IrisReplication.ProfileBuilder.SchemaId.DistinguishesFragmentSets");


//-----------------------------------------------------------------------------
// FMassNetProfileBuilder::BuildFromComposition
//-----------------------------------------------------------------------------

struct FBuild_EmptyCompositionIsNull : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragment types found in composition"), EAutomationExpectedErrorFlags::Contains, 1);

		FMassArchetypeCompositionDescriptor EmptyComposition;
		// A hand-built snapshot, not the project one: building that closes the registration window for the
		// rest of the process.
		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(
			EmptyComposition, FMassNetReplicationExclusions());

		AITEST_NULL("BuildFromComposition is expected to return nullptr for an empty composition", Profile.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBuild_EmptyCompositionIsNull, "System.Mass.IrisReplication.ProfileBuilder.Build.EmptyCompositionIsNull");


struct FBuild_PayloadlessCompositionIsNull : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		// FTestFragment_Float has no UPROPERTYs, so even a non-empty composition built solely from
		// it produces no replicated fields -> builder returns nullptr.
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragments with replicated properties found"), EAutomationExpectedErrorFlags::Contains, 1);

		UScriptStruct* FloatType = FTestFragment_Float::StaticStruct();
		const FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(MakeArrayView(&FloatType, 1));
		const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(Archetype);

		// Explicit rather than defaulted - see FBuild_EmptyCompositionIsNull.
		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(
			Composition, FMassNetReplicationExclusions());

		AITEST_NULL("Composition built from a no-UPROPERTY fragment is expected to produce no profile", Profile.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBuild_PayloadlessCompositionIsNull, "System.Mass.IrisReplication.ProfileBuilder.Build.PayloadlessCompositionIsNull");


struct FBuild_FromArchetype : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		UScriptStruct* FragmentTypes[] = { FTestFragment_Int::StaticStruct(), FTestFragment_Large::StaticStruct() };
		const FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(MakeArrayView(FragmentTypes, UE_ARRAY_COUNT(FragmentTypes)));
		const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(Archetype);

		// Explicit rather than defaulted - see FBuild_EmptyCompositionIsNull.
		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(
			Composition, FMassNetReplicationExclusions());

		AITEST_NOT_NULL("BuildFromComposition is expected to return a profile for payload-bearing fragments", Profile.Get());
		if (!Profile.IsValid())
		{
			return false;
		}

		AITEST_EQUAL("Profile is expected to contain both payload-bearing fragments", Profile->Fragments.Num(), 2);
		AITEST_NOT_EQUAL("Profile SchemaId is expected to be valid (non-zero)", Profile->SchemaId, InvalidMassNetSchemaId);

		const uint32 ExpectedTotal = static_cast<uint32>(sizeof(int32)) + 64u;
		AITEST_EQUAL("TotalReplicatedSize is expected to be the sum of field sizes (sizeof(int32)+64)", static_cast<int32>(Profile->TotalReplicatedSize), static_cast<int32>(ExpectedTotal));
		AITEST_EQUAL("SlotSize is expected to match TotalReplicatedSize (no padding)", Profile->SlotSize, Profile->TotalReplicatedSize);
		AITEST_EQUAL("SlotFieldOffsets is expected to hold one entry per replicated field", Profile->SlotFieldOffsets.Num(), 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBuild_FromArchetype, "System.Mass.IrisReplication.ProfileBuilder.Build.FromArchetype");


struct FBuild_SlotOffsetsAreCumulative : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		UScriptStruct* FragmentTypes[] = { FTestFragment_Int::StaticStruct(), FTestFragment_Large::StaticStruct() };
		const FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(MakeArrayView(FragmentTypes, UE_ARRAY_COUNT(FragmentTypes)));
		const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(Archetype);

		// Explicit rather than defaulted - see FBuild_EmptyCompositionIsNull.
		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(
			Composition, FMassNetReplicationExclusions());
		AITEST_NOT_NULL("Expected a valid profile to inspect slot offsets", Profile.Get());
		if (!Profile.IsValid())
		{
			return false;
		}

		uint32 PreviousOffset = 0;
		for (int32 Idx = 0; Idx < Profile->SlotFieldOffsets.Num(); ++Idx)
		{
			const uint32 Offset = Profile->SlotFieldOffsets[Idx];
			AITEST_TRUE("Slot offsets are expected to be monotonically non-decreasing", Offset >= PreviousOffset);
			AITEST_TRUE("Slot offsets are expected to lie inside the slot", Offset < Profile->SlotSize);
			PreviousOffset = Offset;
		}

		// Terminal compactness: the last field's offset plus its size must equal SlotSize exactly, so
		// the layout wastes no trailing space. The last field's size is the last per-property size in
		// the (FName-sorted) Fragments list; recover it the same way BuildSlotLayout laid it out.
		uint32 LastFieldSize = 0;
		for (const FMassNetFragmentFieldDesc& Desc : Profile->Fragments)
		{
			if (Desc.Serializer)
			{
				LastFieldSize = Desc.TotalFieldSize;
			}
			else
			{
				for (const FProperty* Prop : Desc.Properties)
				{
					LastFieldSize = static_cast<uint32>(Prop->GetSize());
				}
			}
		}
		AITEST_TRUE("SlotFieldOffsets is expected to be non-empty for a payload-bearing profile", Profile->SlotFieldOffsets.Num() > 0);
		const uint32 LastOffset = Profile->SlotFieldOffsets.Last();
		AITEST_EQUAL("Last offset + last field size is expected to equal SlotSize (no trailing waste)"
			, LastOffset + LastFieldSize, Profile->SlotSize);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBuild_SlotOffsetsAreCumulative, "System.Mass.IrisReplication.ProfileBuilder.Build.SlotOffsetsAreCumulative");


//-----------------------------------------------------------------------------
// ReplicatedOnce + exclusions: the resolved classifier (INI and registry rules both land here)
//-----------------------------------------------------------------------------

namespace ExclusionHelpers
{
	// Build already-resolved exclusions by hand (no global INI dependency). Returns the resolved type, not
	// the unresolved snapshot: these carry no scoped rules, so a caller that needs the snapshot form passes
	// the result to its constructor. The runtime lookups key by GetFName(), so the maps
	// are populated the same way; Parse's prefix normalization is a parse-time concern that does not apply.
	FMassNetResolvedExclusions MakeReplicateOnce(const UScriptStruct* FragmentType, const TCHAR* PropertyName)
	{
		FMassNetResolvedExclusions Exclusions;
		Exclusions.ReplicateOnceByFragment.FindOrAdd(FragmentType->GetFName()).Add(FName(PropertyName));
		return Exclusions;
	}

	FMassNetResolvedExclusions MakeExcludedProperty(const UScriptStruct* FragmentType, const TCHAR* PropertyName)
	{
		FMassNetResolvedExclusions Exclusions;
		Exclusions.ExcludedPropsByFragment.FindOrAdd(FragmentType->GetFName()).Add(FName(PropertyName));
		return Exclusions;
	}

	FMassNetResolvedExclusions MakeExcludedFragment(const UScriptStruct* FragmentType)
	{
		FMassNetResolvedExclusions Exclusions;
		// Keyed by path name to match IsFragmentExcluded / Parse (see MassNetReplicationExclusions.cpp).
		Exclusions.ExcludedFragments.Add(FName(*FragmentType->GetPathName()));
		return Exclusions;
	}
}

// ScanFragment with a ReplicateOnce entry routes that field to InitialOnly, leaving the rest
// per-frame.
struct FReplicatedOnce_ScanPartitions : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetResolvedExclusions Exclusions = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*Type, Exclusions);

		AITEST_EQUAL("The non-listed int32 is expected in the per-frame Properties set", Desc.Properties.Num(), 1);
		AITEST_EQUAL("The ReplicateOnce-listed int32 is expected in the InitialOnlyProperties set", Desc.InitialOnlyProperties.Num(), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ScanPartitions, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ScanPartitions");


// TotalFieldSize stays per-frame-only (must NOT include the ReplicateOnce field's bytes);
// InitialOnlyFieldSize accounts for exactly the ReplicateOnce field. This is the invariant that, if
// violated, silently corrupts absent-fragment buffer offsets in the sync/apply loops.
struct FReplicatedOnce_TotalFieldSizeInvariant : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetResolvedExclusions Exclusions = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*Type, Exclusions);

		AITEST_EQUAL("TotalFieldSize is expected to cover only the per-frame field (sizeof(int32))"
			, static_cast<int32>(Desc.TotalFieldSize), static_cast<int32>(sizeof(int32)));
		AITEST_EQUAL("InitialOnlyFieldSize is expected to cover only the ReplicateOnce field (sizeof(int32))"
			, static_cast<int32>(Desc.InitialOnlyFieldSize), static_cast<int32>(sizeof(int32)));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_TotalFieldSizeInvariant, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.FieldSizeInvariant");


// SchemaId must change when a field moves between the per-frame and initial-only sets, holding
// EVERYTHING else fixed (same fragment type, same property, same size). This isolates the partition
// discriminator in ComputeSchemaId: without it the two descs fold an identical (name, type, size,
// Ordinal) tuple and a server/client skew would pass the handshake then desync the per-frame
// buffer. Built by hand (not via ScanFragment) precisely so the only difference is which set the
// property sits in.
struct FReplicatedOnce_SchemaIdPartition : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_BothPerFrame::StaticStruct();
		const FProperty* Prop = FindFProperty<FProperty>(Type, TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to resolve the 'Cosmetic' property by name", Prop);
		if (Prop == nullptr)
		{
			return false;
		}

		FMassNetFragmentFieldDesc AsPerFrame(*Type);
		AsPerFrame.Properties.Add(Prop);
		AsPerFrame.TotalFieldSize = static_cast<uint32>(Prop->GetSize());

		FMassNetFragmentFieldDesc AsInitialOnly(*Type);
		AsInitialOnly.InitialOnlyProperties.Add(Prop);
		AsInitialOnly.InitialOnlyFieldSize = static_cast<uint32>(Prop->GetSize());

		TArray<FMassNetFragmentFieldDesc> PerFrameSet;
		PerFrameSet.Add(AsPerFrame);
		TArray<FMassNetFragmentFieldDesc> InitialOnlySet;
		InitialOnlySet.Add(AsInitialOnly);

		const FMassNetSchemaId IdPerFrame = FMassNetProfileBuilder::ComputeSchemaId(PerFrameSet);
		const FMassNetSchemaId IdInitialOnly = FMassNetProfileBuilder::ComputeSchemaId(InitialOnlySet);

		AITEST_NOT_EQUAL("Moving a field between per-frame and initial-only must change the SchemaId"
			, IdPerFrame, IdInitialOnly);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_SchemaIdPartition, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.SchemaIdPartition");


// Divergence safety: the SAME fragment scanned with two DIFFERENT exclusion configs (one marks a
// field ReplicateOnce, one does not) yields descs that ComputeSchemaId hashes differently. This is
// the mechanism that turns a server/client INI mismatch into a hard handshake reject instead of a
// silent per-frame buffer desync.
struct FReplicatedOnce_SchemaIdDiverges : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		const FMassNetResolvedExclusions WithReplicateOnce = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));
		const FMassNetResolvedExclusions WithoutReplicateOnce; // empty - all per-frame

		TArray<FMassNetFragmentFieldDesc> SetA;
		SetA.Add(FMassNetProfileBuilder::ScanFragment(*Type, WithReplicateOnce));
		TArray<FMassNetFragmentFieldDesc> SetB;
		SetB.Add(FMassNetProfileBuilder::ScanFragment(*Type, WithoutReplicateOnce));

		const FMassNetSchemaId IdA = FMassNetProfileBuilder::ComputeSchemaId(SetA);
		const FMassNetSchemaId IdB = FMassNetProfileBuilder::ComputeSchemaId(SetB);

		AITEST_NOT_EQUAL("Two different exclusion configs over the same fragment must produce distinct SchemaIds"
			, IdA, IdB);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_SchemaIdDiverges, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.SchemaIdDivergesOnConfig");


// Empty config == baseline: with no exclusions, every POD field stays per-frame and the initial-only set
// is empty, so the classifier is purely additive.
struct FReplicatedOnce_EmptyConfigIsBaseline : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetResolvedExclusions Empty;

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*Type, Empty);

		AITEST_EQUAL("With no exclusions both fields are expected in the per-frame Properties set", Desc.Properties.Num(), 2);
		AITEST_EQUAL("With no exclusions the InitialOnlyProperties set is expected to be empty", Desc.InitialOnlyProperties.Num(), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_EmptyConfigIsBaseline, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.EmptyConfigIsBaseline");


// Per-property NotReplicated (INI): a field in ExcludedPropsByFragment lands in neither set, and
// contributes to neither TotalFieldSize nor InitialOnlyFieldSize.
struct FReplicatedOnce_ExcludedPropertyDropped : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetResolvedExclusions Exclusions = ExclusionHelpers::MakeExcludedProperty(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*Type, Exclusions);

		AITEST_EQUAL("Only the non-excluded field is expected in the per-frame Properties set", Desc.Properties.Num(), 1);
		AITEST_EQUAL("An excluded property is expected in neither set (InitialOnly empty)", Desc.InitialOnlyProperties.Num(), 0);
		AITEST_EQUAL("TotalFieldSize is expected to cover only the surviving field (sizeof(int32))"
			, static_cast<int32>(Desc.TotalFieldSize), static_cast<int32>(sizeof(int32)));
		AITEST_EQUAL("InitialOnlyFieldSize is expected to be zero when nothing is ReplicateOnce"
			, static_cast<int32>(Desc.InitialOnlyFieldSize), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ExcludedPropertyDropped, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.LayoutExcludesConfig");


// A fragment whose only replicated field is ReplicateOnce still produces a payload-bearing desc
// (InitialOnlyProperties non-empty, Properties empty), and its bytes land in InitialOnlyFieldSize.
struct FReplicatedOnce_InitialOnlyAdmitted : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_ConfigOnly::StaticStruct();
		const FMassNetResolvedExclusions Exclusions = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*Type, Exclusions);

		AITEST_EQUAL("An initial-only-only fragment is expected to contribute zero per-frame fields", Desc.Properties.Num(), 0);
		AITEST_EQUAL("An initial-only-only fragment is expected to have one InitialOnly field", Desc.InitialOnlyProperties.Num(), 1);
		AITEST_EQUAL("An initial-only-only fragment is expected to contribute zero per-frame bytes"
			, static_cast<int32>(Desc.TotalFieldSize), 0);
		AITEST_EQUAL("An initial-only-only fragment's bytes are expected in InitialOnlyFieldSize (sizeof(int32))"
			, static_cast<int32>(Desc.InitialOnlyFieldSize), static_cast<int32>(sizeof(int32)));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_InitialOnlyAdmitted, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ConfigOnlyAdmitted");


// Whole-fragment exclusion: a fragment in ExcludedFragments is dropped from the built profile
// entirely. Uses the BuildFromComposition overload that takes an injected exclusions snapshot so
// no global INI state is touched.
struct FReplicatedOnce_WholeFragmentExcluded : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		// Archetype with two payload-bearing fragments; exclude one.
		UScriptStruct* FragmentTypes[] = { FTestFragment_Int::StaticStruct(), FTestFragment_Large::StaticStruct() };
		const FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(MakeArrayView(FragmentTypes, UE_ARRAY_COUNT(FragmentTypes)));
		const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(Archetype);

		const FMassNetReplicationExclusions Exclusions(
			ExclusionHelpers::MakeExcludedFragment(FTestFragment_Int::StaticStruct()));

		const TSharedPtr<FMassNetReplicationProfile> Profile =
			FMassNetProfileBuilder::BuildFromComposition(Composition, Exclusions);

		AITEST_NOT_NULL("The non-excluded fragment is expected to keep the profile non-null", Profile.Get());
		if (!Profile.IsValid())
		{
			return false;
		}

		AITEST_EQUAL("The excluded fragment is expected to be dropped, leaving exactly one", Profile->Fragments.Num(), 1);
		const bool bExcludedAbsent = Profile->Fragments[0].FragmentType != FTestFragment_Int::StaticStruct();
		AITEST_TRUE("The remaining fragment is expected to be the non-excluded one", bExcludedAbsent);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_WholeFragmentExcluded, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.WholeFragmentExcluded");


// Excluding the ONLY payload-bearing fragment yields a null profile (no replicated fields left).
struct FReplicatedOnce_ExcludeAllYieldsNull : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragments with replicated properties found"), EAutomationExpectedErrorFlags::Contains, 1);

		UScriptStruct* IntType = FTestFragment_Int::StaticStruct();
		const FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(MakeArrayView(&IntType, 1));
		const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(Archetype);

		const FMassNetReplicationExclusions Exclusions(ExclusionHelpers::MakeExcludedFragment(IntType));

		const TSharedPtr<FMassNetReplicationProfile> Profile =
			FMassNetProfileBuilder::BuildFromComposition(Composition, Exclusions);

		AITEST_NULL("Excluding the only payload fragment is expected to produce no profile", Profile.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ExcludeAllYieldsNull, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ExcludeAllYieldsNull");


// Parse() must resolve an authored fragment name written in the C++ form WITH the leading type
// prefix ("FReplicatedOnceTestFragment_Mixed") to the real fragment, whose reflection GetFName() is
// the prefix-LESS form ("ReplicatedOnceTestFragment_Mixed"). This is the load-order-independent
// both-keys behavior: the parser registers both forms as keys, so the prefixed authored entry still
// classifies the field whose live type reports the prefix-less name. A regression here (e.g. keying
// only the stripped form, or a load-order-dependent guard) would silently drop the entry and, worse,
// could diverge the SchemaId between server and client.
struct FReplicatedOnce_ParseResolvesPrefixedName : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		// NewObject inherits the CDO's config-loaded lists (the live project INI); clear them so this
		// test is hermetic and cannot false-pass on a pre-existing project entry.
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();
		// Author the C++ prefixed form on purpose - the reflection name is prefix-less.
		Settings->ReplicateOnceProperties.Add(TEXT("FReplicatedOnceTestFragment_Mixed::Cosmetic"));
		Settings->ExcludedProperties.Add(TEXT("FReplicatedOnceTestFragment_Mixed::PerFrame"));

		const FMassNetResolvedExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		// Lookups key on the live type's GetFName() (prefix-less); the prefixed authored entry must
		// still match through the registered candidate key.
		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		const FProperty* PerFrameProp = Type->FindPropertyByName(TEXT("PerFrame"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_NOT_NULL("Expected to find the PerFrame property by reflection", PerFrameProp);

		AITEST_TRUE("Prefixed ReplicateOnce entry is expected to classify the field on the prefix-less type"
			, Parsed.IsPropertyReplicateOnce(Type, CosmeticProp));
		AITEST_TRUE("Prefixed ExcludedProperties entry is expected to classify the field on the prefix-less type"
			, Parsed.IsPropertyExcluded(Type, PerFrameProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseResolvesPrefixedName, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseResolvesPrefixedName");


// The mirror case: an authored entry written in the prefix-LESS reflection form
// ("ReplicatedOnceTestFragment_Mixed") must also resolve. Both forms are accepted; this guards the
// verbatim key registration so a future change can't regress the plain reflection-name path.
struct FReplicatedOnce_ParseResolvesPrefixlessName : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		// Clear CDO-inherited (live INI) lists so the test is hermetic - see the prefixed-name test.
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();
		Settings->ReplicateOnceProperties.Add(TEXT("ReplicatedOnceTestFragment_Mixed::Cosmetic"));

		const FMassNetResolvedExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("Prefix-less ReplicateOnce entry is expected to classify the field"
			, Parsed.IsPropertyReplicateOnce(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseResolvesPrefixlessName, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseResolvesPrefixlessName");


// Drive ExcludedFragments through the real FInstancedStruct -> Parse path (the production wiring the
// other exclusion tests bypass via the hand-built helper). Proves the type-picked entry is keyed by
// PATH name (not short FName), and that a blank/unset picker row warns and is ignored without crashing.
struct FReplicatedOnce_ParseExcludedFragmentPicker : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("ExcludedFragments entry is unset"), EAutomationExpectedErrorFlags::Contains, 1);

		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();

		FInstancedStruct Picked;
		Picked.InitializeAs(Type);
		Settings->ExcludedFragments.Add(Picked);
		Settings->ExcludedFragments.Add(FInstancedStruct());

		const FMassNetResolvedExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		AITEST_TRUE("FInstancedStruct-picked fragment is expected to be excluded after Parse"
			, Parsed.IsFragmentExcluded(Type));
		// Pin path-keying specifically: the stored key must be the module-qualified path name, NOT the
		// short FName, so a same-short-named fragment from another module stays unaffected.
		AITEST_TRUE("ExcludedFragments is expected to be keyed by GetPathName()"
			, Parsed.ExcludedFragments.Contains(FName(*Type->GetPathName())));
		AITEST_FALSE("ExcludedFragments must NOT be keyed by the short FName"
			, Parsed.ExcludedFragments.Contains(Type->GetFName()));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseExcludedFragmentPicker, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseExcludedFragmentPicker");


// ExcludedFragments entries that are not Mass fragment types (config text and script edits bypass the
// editor picker's BaseStruct filter) are dropped with a warning; FMassFragment itself is rejected, as in
// the picker, and a real fragment next to them still resolves.
struct FReplicatedOnce_ParseDropsNonFragmentTypes : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("is not a type derived from FMassFragment"), EAutomationExpectedErrorFlags::Contains, 2);

		const UScriptStruct* Fragment = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();

		FInstancedStruct NotAFragment;
		NotAFragment.InitializeAs(TBaseStructure<FVector>::Get());
		FInstancedStruct BaseFragment;
		BaseFragment.InitializeAs(FMassFragment::StaticStruct());
		FInstancedStruct RealFragment;
		RealFragment.InitializeAs(Fragment);
		Settings->ExcludedFragments.Add(NotAFragment);
		Settings->ExcludedFragments.Add(BaseFragment);
		Settings->ExcludedFragments.Add(RealFragment);

		const FMassNetResolvedExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		AITEST_EQUAL("Only the real fragment is expected to be excluded", Parsed.ExcludedFragments.Num(), 1);
		AITEST_TRUE("The real fragment is expected to be excluded", Parsed.IsFragmentExcluded(Fragment));
		AITEST_FALSE("A non-fragment struct must not be excluded"
			, Parsed.ExcludedFragments.Contains(FName(*TBaseStructure<FVector>::Get()->GetPathName())));
		AITEST_FALSE("FMassFragment itself must not be excluded"
			, Parsed.ExcludedFragments.Contains(FName(*FMassFragment::StaticStruct()->GetPathName())));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseDropsNonFragmentTypes, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseDropsNonFragmentTypes");

#if WITH_METADATA
// Scripts edit the settings through the class default object, so the class must be a Python type. Pins this
// class's own flags: PythonType set and BlueprintType not set on it (a parent's flags are not checked).
struct FSettings_PythonTypeWithoutBlueprintType : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UClass* SettingsClass = UMassIrisReplicationSettings::StaticClass();
		AITEST_TRUE("UMassIrisReplicationSettings is expected to be a Python type", SettingsClass->HasMetaData(TEXT("PythonType")));
		AITEST_FALSE("UMassIrisReplicationSettings is not expected to be a Blueprint type", SettingsClass->GetBoolMetaData(TEXT("BlueprintType")));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSettings_PythonTypeWithoutBlueprintType, "System.Mass.IrisReplication.Settings.PythonTypeWithoutBlueprintType");
#endif // WITH_METADATA

// These compare against hand-built tables: building the process-wide snapshot here would close the
// registration window for any module or GameFeature that registers rules later in the session.

// Entries that parse to the same table are not a change; an entry that parses to something new is.
struct FSettings_DivergenceComparesParsedTables : FAITestBase
{
	virtual bool InstantTest() override
	{
		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Reset();
		Settings->ExcludedProperties.Reset();
		Settings->ReplicateOnceProperties.Reset();

		FMassNetResolvedExclusions Expected;
		AITEST_FALSE("Empty lists are expected to match an empty table"
			, FMassNetReplicationExclusions::HasSettingsDivergedFrom(*Settings, Expected));

		Settings->ExcludedProperties.Add(TEXT("NoQualifierSeparator"));
		AITEST_FALSE("A malformed entry is dropped by the parse, so it is not expected to count as a change"
			, FMassNetReplicationExclusions::HasSettingsDivergedFrom(*Settings, Expected));

		FInstancedStruct RealFragment;
		RealFragment.InitializeAs(FReplicatedOnceTestFragment_Mixed::StaticStruct());
		Settings->ExcludedFragments.Add(RealFragment);
		AITEST_TRUE("A newly excluded fragment is expected to count as a change"
			, FMassNetReplicationExclusions::HasSettingsDivergedFrom(*Settings, Expected));

		Expected.ExcludedFragments.Add(FName(*FReplicatedOnceTestFragment_Mixed::StaticStruct()->GetPathName()));
		AITEST_FALSE("A table that already excludes the fragment is expected to match"
			, FMassNetReplicationExclusions::HasSettingsDivergedFrom(*Settings, Expected));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSettings_DivergenceComparesParsedTables, "System.Mass.IrisReplication.Settings.DivergenceComparesParsedTables");

// A property listed in BOTH ExcludedProperties and ReplicateOnceProperties: Parse records both, and
// exclusion wins at scan time. The diagnostic lives in ScanFragment (see ScanReportsDeadReplicateOnce),
// so nothing here asserts a warning.
struct FReplicatedOnce_ParseConflictExclusionWins : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();
		Settings->ExcludedProperties.Add(TEXT("ReplicatedOnceTestFragment_Mixed::Cosmetic"));
		Settings->ReplicateOnceProperties.Add(TEXT("ReplicatedOnceTestFragment_Mixed::Cosmetic"));

		const FMassNetResolvedExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("A conflicting property is expected to be EXCLUDED (exclusion wins)"
			, Parsed.IsPropertyExcluded(Type, CosmeticProp));
		AITEST_TRUE("The conflicting property is also recorded ReplicateOnce, but exclusion takes effect at scan time"
			, Parsed.IsPropertyReplicateOnce(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseConflictExclusionWins
	, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseConflictExclusionWins");


// Same conflict, authored in the PREFIXED form ("FReplicatedOnceTestFragment_Mixed::Cosmetic").
// FragmentNameCandidates expands it to two keys ({FReplicatedOnceTestFragment_Mixed,
// ReplicatedOnceTestFragment_Mixed}) in both maps; either spelling must still resolve to the same
// classification.
struct FReplicatedOnce_ParseConflictPrefixedForm : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();
		Settings->ExcludedProperties.Add(TEXT("FReplicatedOnceTestFragment_Mixed::Cosmetic"));
		Settings->ReplicateOnceProperties.Add(TEXT("FReplicatedOnceTestFragment_Mixed::Cosmetic"));

		const FMassNetResolvedExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("A conflicting property is expected to be EXCLUDED (exclusion wins)"
			, Parsed.IsPropertyExcluded(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseConflictPrefixedForm
	, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseConflictPrefixedForm");


// The dead-ReplicateOnce conflict is reported by the scan, which is the only point where the fragment and
// the property are real rather than candidate name keys.
struct FReplicatedOnce_ScanReportsDeadReplicateOnce : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("is both excluded and ReplicateOnce")
			, EAutomationExpectedErrorFlags::Contains, 1);

		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		FMassNetResolvedExclusions Exclusions;
		Exclusions.ExcludedPropsByFragment.FindOrAdd(Type->GetFName()).Add(FName("Cosmetic"));
		Exclusions.ReplicateOnceByFragment.FindOrAdd(Type->GetFName()).Add(FName("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*Type, Exclusions);

		AITEST_EQUAL("The conflicting field is expected to be dropped, not shipped once"
			, Desc.InitialOnlyProperties.Num(), 0);
		AITEST_EQUAL("The fragment's other field is expected to survive", Desc.Properties.Num(), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ScanReportsDeadReplicateOnce
	, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ScanReportsDeadReplicateOnce");


//-----------------------------------------------------------------------------
// Marker-scoped exclusions: ResolveForFragmentSet
//-----------------------------------------------------------------------------

namespace ScopedHelpers
{
	// Stands in for a real marker: two plain POD UPROPERTYs, so it is payload-bearing by default.
	// FScoped_ExcludedMarkerShipsInHeader deliberately excludes it to build the negative control.
	const UScriptStruct* Marker()
	{
		return FReplicatedOnceTestFragment_BothPerFrame::StaticStruct();
	}

	/**
	 * Register through the registry rather than hand-building FMassNetScopedExclusionEntry, so these
	 * tests also cover IsWellFormed, the FindPropertyByName validation and AppendTo's fold.
	 *
	 * Stops at AppendTo, which is all the project snapshot does beyond parsing the INI. The one part no
	 * test reaches is the late-registration latch, which needs a process-wide snapshot.
	 *
	 * A caller-owned registry, not the singleton: nothing leaks between tests, and RegisterRule's
	 * late-registration latch is keyed on `this == &Get()` so a local instance is exempt. Keep it that
	 * way - rules registered on the singleton only take effect once folded into the project snapshot, and
	 * building that snapshot latches the registration window shut for every module that loads later.
	 */
	FMassNetReplicationExclusions MakeViaRegistry(TFunctionRef<void(FMassNetReplicationExclusionRegistry&)> Register)
	{
		FMassNetReplicationExclusionRegistry Registry;
		Register(Registry);

		FMassNetReplicationExclusions Exclusions;
		Registry.AppendTo(Exclusions);
		return Exclusions;
	}

	// Two helpers, one per rule shape, rather than one taking an optional PropertyName: whole-fragment
	// ReplicateOnce is not representable, and a combined helper could only reject it at runtime.
	FMassNetReplicationExclusions MakeScopedProperty(const UScriptStruct* Target, FName PropertyName
		, EMassNetScopedRuleKind Kind, const UScriptStruct* RequiresFragment)
	{
		return MakeViaRegistry([Target, PropertyName, Kind, RequiresFragment](FMassNetReplicationExclusionRegistry& Registry)
		{
			if (Kind == EMassNetScopedRuleKind::Exclude)
			{
				Registry.RegisterExcludedProperty(Target, PropertyName, RequiresFragment, "TestSuite");
			}
			else
			{
				Registry.RegisterReplicateOnceProperty(Target, PropertyName, RequiresFragment, "TestSuite");
			}
		});
	}

	FMassNetReplicationExclusions MakeScopedFragment(const UScriptStruct* Target, const UScriptStruct* RequiresFragment)
	{
		return MakeViaRegistry([Target, RequiresFragment](FMassNetReplicationExclusionRegistry& Registry)
		{
			Registry.RegisterExcludedFragment(Target, RequiresFragment, "TestSuite");
		});
	}

	// The set a client recovers from the creation header: the fragments that survived the server's pass.
	// Set, not order (BuildSlotLayout has already FName-sorted these, and SchemaId is order-invariant).
	TArray<const UScriptStruct*> WireFragmentTypes(const FMassNetReplicationProfile& Profile)
	{
		TArray<const UScriptStruct*> Types;
		Types.Reserve(Profile.Fragments.Num());
		for (const FMassNetFragmentFieldDesc& Desc : Profile.Fragments)
		{
			Types.Add(Desc.FragmentType);
		}
		return Types;
	}

	/**
	 * Re-derives a SchemaId the way a client would: resolve against the wire set, rescan, hash. Shared by
	 * the two SchemaId tests so they cannot drift apart from each other.
	 *
	 * Covers the classification half of BuildClientProfile only. Its path-name resolution and its
	 * IsChildOf(FMassFragment) reject are covered by MassNetClientRefusalTest.cpp; the "No replicated
	 * fragments resolved" reject and the SchemaId-mismatch reject are covered nowhere.
	 */
	FMassNetSchemaId ReplayClientSchemaId(const FMassNetReplicationExclusions& Exclusions
		, TConstArrayView<const UScriptStruct*> WireTypes
		, TConstArrayView<FName> ExtraScopePaths = {})
	{
		// Mirrors UMassNetClientSubsystem::BuildClientProfile: resolve against the wire set plus whatever
		// payload-less markers the header carried.
		TArray<FName> ScopePaths;
		TStringBuilder<256> PathBuilder;
		for (const UScriptStruct* FragmentType : WireTypes)
		{
			PathBuilder.Reset();
			FragmentType->GetPathName(nullptr, PathBuilder);
			ScopePaths.Add(FName(PathBuilder.ToView()));
		}
		for (const FName Extra : ExtraScopePaths)
		{
			ScopePaths.AddUnique(Extra);
		}
		const FMassNetResolvedExclusions Resolved = Exclusions.ResolveForFragmentPaths(ScopePaths);

		TArray<FMassNetFragmentFieldDesc> ClientFragments;
		for (const UScriptStruct* FragmentType : WireTypes)
		{
			FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(*FragmentType, Resolved);
			if (Desc.HasPayload())
			{
				ClientFragments.Add(MoveTemp(Desc));
			}
		}
		return FMassNetProfileBuilder::ComputeSchemaId(ClientFragments);
	}
}

// A scoped rule applies when its marker is in the fragment set.
struct FScoped_FiresWhenMarkerPresent : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeScopedProperty(
			Type, "Cosmetic", EMassNetScopedRuleKind::Exclude, ScopedHelpers::Marker());

		const TArray<const UScriptStruct*> WithMarker = { Type, ScopedHelpers::Marker() };
		const FMassNetResolvedExclusions Resolved = Exclusions.ResolveForFragmentSet(WithMarker);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("A scoped exclusion is expected to apply once its marker is in the fragment set"
			, Resolved.IsPropertyExcluded(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScoped_FiresWhenMarkerPresent, "System.Mass.IrisReplication.ProfileBuilder.Scoped.FiresWhenMarkerPresent");


// The point of scoping: the same rule must NOT touch an archetype without the marker.
struct FScoped_InertWhenMarkerAbsent : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeScopedProperty(
			Type, "Cosmetic", EMassNetScopedRuleKind::Exclude, ScopedHelpers::Marker());

		const TArray<const UScriptStruct*> WithoutMarker = { Type, FTestFragment_Int::StaticStruct() };
		const FMassNetResolvedExclusions Resolved = Exclusions.ResolveForFragmentSet(WithoutMarker);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_FALSE("A scoped exclusion is expected to be inert without its marker"
			, Resolved.IsPropertyExcluded(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScoped_InertWhenMarkerAbsent, "System.Mass.IrisReplication.ProfileBuilder.Scoped.InertWhenMarkerAbsent");


// A scoped ReplicateOnce rule routes its field to the initial-only set, same as the INI list does.
struct FScoped_ReplicateOnceFires : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeScopedProperty(
			Type, "Cosmetic", EMassNetScopedRuleKind::ReplicateOnce, ScopedHelpers::Marker());

		const TArray<const UScriptStruct*> WithMarker = { Type, ScopedHelpers::Marker() };
		const FMassNetFragmentFieldDesc Desc =
			FMassNetProfileBuilder::ScanFragment(*Type, Exclusions.ResolveForFragmentSet(WithMarker));

		AITEST_EQUAL("A scoped ReplicateOnce field is expected to leave one per-frame field", Desc.Properties.Num(), 1);
		AITEST_EQUAL("A scoped ReplicateOnce field is expected to land in the initial-only set"
			, Desc.InitialOnlyProperties.Num(), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScoped_ReplicateOnceFires, "System.Mass.IrisReplication.ProfileBuilder.Scoped.ReplicateOnceFires");


// Both resolution paths: with no scoped rules the flat set survives resolution unchanged, and with a
// scoped rule whose marker is absent the bake runs but contributes nothing.
struct FScoped_EmptyRulesPassThrough : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions(
			ExclusionHelpers::MakeExcludedProperty(Type, TEXT("Cosmetic")));

		const TArray<const UScriptStruct*> AnySet = { Type };
		const FMassNetResolvedExclusions Resolved = Exclusions.ResolveForFragmentSet(AnySet);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("Flat exclusions are expected to survive resolution untouched"
			, Resolved.IsPropertyExcluded(Type, CosmeticProp));

		// The same flat exclusion alongside a scoped rule whose marker is absent: the flat one still applies,
		// the scoped one must not leak into the result. The bake runs here because scoped rules exist, and
		// arms nothing - which a snapshot carrying no scoped rules at all could not distinguish.
		const FMassNetReplicationExclusions WithInertScope = ScopedHelpers::MakeViaRegistry(
			[Type](FMassNetReplicationExclusionRegistry& Registry)
			{
				Registry.RegisterExcludedProperty(Type, "PerFrame", ScopedHelpers::Marker(), "TestSuite");
				Registry.RegisterExcludedProperty(Type, "Cosmetic", nullptr, "TestSuite");
			});

		const TArray<const UScriptStruct*> NoMarker = { Type };
		const FMassNetResolvedExclusions InertResolved = WithInertScope.ResolveForFragmentSet(NoMarker);

		const FProperty* PerFrameProp = Type->FindPropertyByName(TEXT("PerFrame"));
		AITEST_NOT_NULL("Expected to find the PerFrame property by reflection", PerFrameProp);
		AITEST_TRUE("The flat exclusion is expected to apply regardless of the inert scoped rule"
			, InertResolved.IsPropertyExcluded(Type, CosmeticProp));
		AITEST_FALSE("The scoped rule's target must not be excluded when its marker is absent"
			, InertResolved.IsPropertyExcluded(Type, PerFrameProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScoped_EmptyRulesPassThrough, "System.Mass.IrisReplication.ProfileBuilder.Scoped.EmptyRulesPassThrough");


// A scoped whole-fragment rule drops its target only when the marker is in the archetype.
struct FScoped_WholeFragmentByArchetype : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Excluded = FTestFragment_Int::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeScopedFragment(
			Excluded, ScopedHelpers::Marker());

		// Through Marker() and Excluded, not the literal types: the rule is built from both, so hard-coding
		// either here would let a repoint silently decouple the archetype from the rule and leave the
		// assertions vacuous.
		const UScriptStruct* WithMarkerTypes[] = { Excluded, FTestFragment_Large::StaticStruct()
			, ScopedHelpers::Marker() };
		const FMassArchetypeHandle WithMarkerArchetype =
			EntityManager->CreateArchetype(MakeArrayView(WithMarkerTypes, UE_ARRAY_COUNT(WithMarkerTypes)));
		const TSharedPtr<FMassNetReplicationProfile> WithMarkerProfile = FMassNetProfileBuilder::BuildFromComposition(
			EntityManager->GetArchetypeComposition(WithMarkerArchetype), Exclusions);

		AITEST_NOT_NULL("Expected a profile for the marker-bearing archetype", WithMarkerProfile.Get());
		if (!WithMarkerProfile.IsValid())
		{
			return false;
		}
		AITEST_EQUAL("The scoped whole-fragment rule is expected to drop its target, leaving two fragments"
			, WithMarkerProfile->Fragments.Num(), 2);
		AITEST_FALSE("The scoped-out fragment is expected to be absent from the profile"
			, ScopedHelpers::WireFragmentTypes(*WithMarkerProfile).Contains(Excluded));

		const UScriptStruct* NoMarkerTypes[] = { Excluded, FTestFragment_Large::StaticStruct() };
		const FMassArchetypeHandle NoMarkerArchetype =
			EntityManager->CreateArchetype(MakeArrayView(NoMarkerTypes, UE_ARRAY_COUNT(NoMarkerTypes)));
		const TSharedPtr<FMassNetReplicationProfile> NoMarkerProfile = FMassNetProfileBuilder::BuildFromComposition(
			EntityManager->GetArchetypeComposition(NoMarkerArchetype), Exclusions);

		AITEST_NOT_NULL("Expected a profile for the marker-less archetype", NoMarkerProfile.Get());
		if (!NoMarkerProfile.IsValid())
		{
			return false;
		}
		AITEST_TRUE("Without the marker the same fragment is expected to keep replicating"
			, ScopedHelpers::WireFragmentTypes(*NoMarkerProfile).Contains(Excluded));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScoped_WholeFragmentByArchetype, "System.Mass.IrisReplication.ProfileBuilder.Scoped.WholeFragmentByArchetype");


// The determinism contract. Server resolves against the RAW composition, client against only the
// fragments that reached the wire. A marker surviving with payload is in both, so both derive the same
// SchemaId; a regression here hard-rejects the connection and breaks replication outright.
struct FScoped_ServerAndClientAgreeOnSchemaId : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Target = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeScopedProperty(
			Target, "Cosmetic", EMassNetScopedRuleKind::Exclude, ScopedHelpers::Marker());

		// FTestFragment_Float has no UPROPERTYs, so it is dropped for zero payload and the client's set is
		// a strict subset of the server's. Without it the two sets would be identical and this test would
		// not exercise the divergence it exists to cover.
		const UScriptStruct* FragmentTypes[] = { Target
			, ScopedHelpers::Marker(), FTestFragment_Int::StaticStruct()
			, FTestFragment_Float::StaticStruct() };
		const FMassArchetypeHandle Archetype =
			EntityManager->CreateArchetype(MakeArrayView(FragmentTypes, UE_ARRAY_COUNT(FragmentTypes)));

		const TSharedPtr<FMassNetReplicationProfile> ServerProfile = FMassNetProfileBuilder::BuildFromComposition(
			EntityManager->GetArchetypeComposition(Archetype), Exclusions);
		AITEST_NOT_NULL("Expected the server to build a profile", ServerProfile.Get());
		if (!ServerProfile.IsValid())
		{
			return false;
		}

		const TArray<const UScriptStruct*> WireTypes = ScopedHelpers::WireFragmentTypes(*ServerProfile);
		AITEST_TRUE("The client's set is expected to be strictly smaller than the server's raw composition"
			, WireTypes.Num() < UE_ARRAY_COUNT(FragmentTypes));
		AITEST_TRUE("The marker is expected to survive into the client's set", WireTypes.Contains(ScopedHelpers::Marker()));

		// Asserted before the SchemaId comparison: a rule that stopped arming would leave both ends
		// classifying Cosmetic as per-frame, so the SchemaIds would still match and the equality below
		// would pass over a broken scan.
		const FMassNetFragmentFieldDesc* TargetDesc = ServerProfile->Fragments.FindByPredicate(
			[Target](const FMassNetFragmentFieldDesc& Desc) { return Desc.FragmentType == Target; });
		AITEST_NOT_NULL("Expected the scoped rule's target fragment in the server profile", TargetDesc);
		if (TargetDesc == nullptr)
		{
			return false;
		}
		AITEST_EQUAL("The armed scoped rule is expected to have dropped 'Cosmetic', leaving one per-frame field"
			, TargetDesc->Properties.Num(), 1);

		AITEST_EQUAL("Server and client are expected to derive the same SchemaId from a payload-bearing marker"
			, ScopedHelpers::ReplayClientSchemaId(Exclusions, WireTypes), ServerProfile->SchemaId);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScoped_ServerAndClientAgreeOnSchemaId, "System.Mass.IrisReplication.ProfileBuilder.Scoped.ServerAndClientAgreeOnSchemaId");


// Negative control for the marker constraint: excluding the marker hides it from the wire, so the client
// resolves a DIFFERENT rule set and the SchemaIds diverge. The cached project snapshot drops such rules
// before this can happen, but this test builds its snapshot explicitly and so bypasses that - which is
// also the one path where the divergence remains reachable in production.
struct FScoped_ExcludedMarkerShipsInHeader : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Target = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeViaRegistry(
			[Target](FMassNetReplicationExclusionRegistry& Registry)
			{
				Registry.RegisterExcludedProperty(Target, "Cosmetic", ScopedHelpers::Marker(), "TestSuite");
				Registry.RegisterExcludedFragment(ScopedHelpers::Marker(), nullptr, "TestSuite");
			});

		// Through Marker() for the same reason as FScoped_WholeFragmentByArchetype: hard-coding it would
		// make the wire-set assertion below pass vacuously if Marker() were ever repointed.
		const UScriptStruct* FragmentTypes[] = { Target, ScopedHelpers::Marker() };
		const FMassArchetypeHandle Archetype =
			EntityManager->CreateArchetype(MakeArrayView(FragmentTypes, UE_ARRAY_COUNT(FragmentTypes)));

		const TSharedPtr<FMassNetReplicationProfile> ServerProfile = FMassNetProfileBuilder::BuildFromComposition(
			EntityManager->GetArchetypeComposition(Archetype), Exclusions);
		AITEST_NOT_NULL("Expected the server to build a profile", ServerProfile.Get());
		if (!ServerProfile.IsValid())
		{
			return false;
		}

		const TArray<const UScriptStruct*> WireTypes = ScopedHelpers::WireFragmentTypes(*ServerProfile);
		AITEST_FALSE("An excluded marker is expected to be absent from the wire fragment set"
			, WireTypes.Contains(ScopedHelpers::Marker()));

		AITEST_FALSE("An armed marker absent from the wire set is expected to ship in the header"
			, ServerProfile->ExtraScopePaths.IsEmpty());
		AITEST_EQUAL("Shipping the marker is expected to keep the two ends on one SchemaId"
			, ScopedHelpers::ReplayClientSchemaId(Exclusions, WireTypes, ServerProfile->ExtraScopePaths)
			, ServerProfile->SchemaId);

		// Without it the client cannot know the marker was there, which is the divergence the header field
		// exists to remove.
		AITEST_NOT_EQUAL("Dropping the shipped marker is expected to diverge the SchemaId again"
			, ScopedHelpers::ReplayClientSchemaId(Exclusions, WireTypes), ServerProfile->SchemaId);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScoped_ExcludedMarkerShipsInHeader, "System.Mass.IrisReplication.ProfileBuilder.Scoped.ExcludedMarkerShipsInHeader");


//-----------------------------------------------------------------------------
// FMassNetReplicationExclusionRegistry: validation and folding
//-----------------------------------------------------------------------------

// A property name that resolves to nothing does not reach the folded snapshot, so it cannot become a rule
// that silently matches nothing. Asserted on the fold, not on the registry's own state.
struct FRegistry_RejectsUnknownProperty : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("does not exist"), EAutomationExpectedErrorFlags::Contains, 1);

		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeViaRegistry(
			[](FMassNetReplicationExclusionRegistry& Registry)
			{
				Registry.RegisterExcludedProperty(FReplicatedOnceTestFragment_Mixed::StaticStruct()
					, "NoSuchProperty", ScopedHelpers::Marker(), "TestSuite");
			});

		AITEST_TRUE("A rule naming a non-existent property is expected to be dropped", Exclusions.IsEmpty());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRegistry_RejectsUnknownProperty, "System.Mass.IrisReplication.ProfileBuilder.Registry.RejectsUnknownProperty");


// The target must be an FMassFragment; anything else could never appear in a profile.
struct FRegistry_RejectsNonFragmentTarget : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("is not an FMassFragment"), EAutomationExpectedErrorFlags::Contains, 1);

		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeViaRegistry(
			[](FMassNetReplicationExclusionRegistry& Registry)
			{
				Registry.RegisterExcludedFragment(TBaseStructure<FVector>::Get(), ScopedHelpers::Marker(), "TestSuite");
			});

		AITEST_TRUE("A rule targeting a non-fragment struct is expected to be dropped", Exclusions.IsEmpty());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRegistry_RejectsNonFragmentTarget, "System.Mass.IrisReplication.ProfileBuilder.Registry.RejectsNonFragmentTarget");


// NAME_None is how a whole-fragment rule is spelled, so a per-property entry point must not accept it -
// otherwise the caller silently gets a far wider exclusion than they asked for.
struct FRegistry_RejectsNonePropertyName : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("has no property name"), EAutomationExpectedErrorFlags::Contains, 1);

		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeViaRegistry(
			[](FMassNetReplicationExclusionRegistry& Registry)
			{
				Registry.RegisterExcludedProperty(FReplicatedOnceTestFragment_Mixed::StaticStruct()
					, NAME_None, ScopedHelpers::Marker(), "TestSuite");
			});

		AITEST_TRUE("A per-property rule with no property name is expected to be dropped", Exclusions.IsEmpty());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRegistry_RejectsNonePropertyName, "System.Mass.IrisReplication.ProfileBuilder.Registry.RejectsNonePropertyName");


// A null marker means unconditional, which folds straight into the flat maps: it needs no per-build
// resolution and must behave exactly like the equivalent INI entry.
struct FRegistry_UnconditionalFoldsFlat : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeViaRegistry(
			[Type](FMassNetReplicationExclusionRegistry& Registry)
			{
				Registry.RegisterExcludedProperty(Type, "Cosmetic", /*RequiresFragment=*/nullptr, "TestSuite");
			});

		AITEST_EQUAL("An unconditional rule is expected to leave no scoped rules to resolve"
			, Exclusions.ScopedRules.Num(), 0);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("An unconditional rule is expected to apply against any fragment set"
			, Exclusions.ResolveForFragmentSet({}).IsPropertyExcluded(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRegistry_UnconditionalFoldsFlat, "System.Mass.IrisReplication.ProfileBuilder.Registry.UnconditionalFoldsFlat");


// UnregisterBySource must take only the named owner's rules, so one module unloading cannot disarm
// another's replication contract.
struct FRegistry_UnregisterBySourceIsScoped : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeViaRegistry(
			[Type](FMassNetReplicationExclusionRegistry& Registry)
			{
				Registry.RegisterExcludedProperty(Type, "Cosmetic", ScopedHelpers::Marker(), "GoingAway");
				Registry.RegisterExcludedProperty(Type, "PerFrame", ScopedHelpers::Marker(), "Staying");
				Registry.UnregisterBySource("GoingAway");
			});

		AITEST_EQUAL("Only the surviving owner's rule is expected to remain", Exclusions.ScopedRules.Num(), 1);
		if (Exclusions.ScopedRules.Num() != 1)
		{
			return false;
		}
		AITEST_EQUAL("The remaining rule is expected to belong to the owner that stayed"
			, Exclusions.ScopedRules[0].SourceOwner, FName("Staying"));
		AITEST_EQUAL("The remaining rule is expected to keep its property", Exclusions.ScopedRules[0].Property, FName("PerFrame"));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRegistry_UnregisterBySourceIsScoped, "System.Mass.IrisReplication.ProfileBuilder.Registry.UnregisterBySourceIsScoped");


// The three name fields a folded entry is built from, checked against the type they were derived from.
// Pointer-free-ness itself is a property of FMassNetScopedExclusionEntry's declaration, not something
// these assertions can catch - adding a UScriptStruct* member would leave this test passing.
struct FRegistry_FoldedEntriesAreNameOnly : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Exclusions = ScopedHelpers::MakeScopedProperty(
			Type, "Cosmetic", EMassNetScopedRuleKind::Exclude, ScopedHelpers::Marker());

		AITEST_EQUAL("Expected exactly one folded scoped entry", Exclusions.ScopedRules.Num(), 1);
		if (Exclusions.ScopedRules.Num() != 1)
		{
			return false;
		}

		const FMassNetScopedExclusionEntry& Entry = Exclusions.ScopedRules[0];
		AITEST_EQUAL("The target path is expected to be the module-qualified name"
			, Entry.TargetPath, FName(*Type->GetPathName()));
		AITEST_EQUAL("The target short name is expected to key the per-property maps"
			, Entry.TargetName, Type->GetFName());
		AITEST_EQUAL("The marker is expected to be stored as a path name"
			, Entry.RequiresFragmentPath, FName(*ScopedHelpers::Marker()->GetPathName()));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRegistry_FoldedEntriesAreNameOnly, "System.Mass.IrisReplication.ProfileBuilder.Registry.FoldedEntriesAreNameOnly");

//-----------------------------------------------------------------------------
// ScanFragment object references
//-----------------------------------------------------------------------------

struct FObjectRef_HardObjectCollected : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FObjectRefTestFragment_Object::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("A TObjectPtr<UObject> is expected to replicate as one object reference", Desc.ObjectRefFields.Num(), 1);
		AITEST_EQUAL("An object reference is expected to stay out of the POD state slot", Desc.Properties.Num(), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FObjectRef_HardObjectCollected, "System.Mass.IrisReplication.ProfileBuilder.ObjectRef.HardObjectCollected");


struct FObjectRef_PlainClassCollected : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FObjectRefTestFragment_PlainClass::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("A class reference with UObject as its MetaClass is expected to replicate as one object reference"
			, Desc.ObjectRefFields.Num(), 1);
		AITEST_EQUAL("A class reference is expected to stay out of the POD state slot", Desc.Properties.Num(), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FObjectRef_PlainClassCollected, "System.Mass.IrisReplication.ProfileBuilder.ObjectRef.PlainClassCollected");


struct FObjectRef_TypedClassExcluded : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("ObjectRefTestFragment_TypedClass::ActorClass' holds a class reference to Actor")
			, EAutomationExpectedErrorFlags::Contains, 1);

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FObjectRefTestFragment_TypedClass::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("A TSubclassOf<AActor> is expected to be excluded from the reference array", Desc.ObjectRefFields.Num(), 0);
		AITEST_EQUAL("A TSubclassOf<AActor> is expected to be excluded from the POD state slot", Desc.Properties.Num(), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FObjectRef_TypedClassExcluded, "System.Mass.IrisReplication.ProfileBuilder.ObjectRef.TypedClassExcluded");

struct FObjectRef_NestedTypedClassExcluded : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("ObjectRefTestFragment_NestedTypedClass::Refs' holds a class reference to Actor")
			, EAutomationExpectedErrorFlags::Contains, 1);

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(
			*FObjectRefTestFragment_NestedTypedClass::StaticStruct(), FMassNetResolvedExclusions());

		AITEST_EQUAL("A struct holding a TSubclassOf<AActor> is expected to be excluded from the reference array", Desc.ObjectRefFields.Num(), 0);
		AITEST_EQUAL("A struct holding a TSubclassOf<AActor> is expected to be excluded from the POD state slot", Desc.Properties.Num(), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FObjectRef_NestedTypedClassExcluded, "System.Mass.IrisReplication.ProfileBuilder.ObjectRef.NestedTypedClassExcluded");

struct FObjectRef_AbsentFragmentClearsSlots : FAITestBase
{
	virtual bool InstantTest() override
	{
		const TSharedRef<FMassNetReplicationProfile> Profile = MakeShared<FMassNetReplicationProfile>();
		Profile->Fragments.Add(FMassNetProfileBuilder::ScanFragment(*FObjectRefTestFragment_Object::StaticStruct(), FMassNetResolvedExclusions()));
		Profile->Fragments.Add(FMassNetProfileBuilder::ScanFragment(*FObjectRefTestFragment_PlainClass::StaticStruct(), FMassNetResolvedExclusions()));
		Profile->NumObjectRefs = 2;

		UMassNetGenericProxy* Proxy = NewObject<UMassNetGenericProxy>(GetTransientPackage());
		const uint32 TemplateId = 0;
		Proxy->InitForSchema(Profile, TemplateId);

		FObjectRefTestFragment_Object ObjectFragment;
		ObjectFragment.Object = GetTransientPackage();
		FObjectRefTestFragment_PlainClass ClassFragment;
		ClassFragment.Class = UMassNetGenericProxy::StaticClass();

		TArray<TPair<const FMassNetFragmentFieldDesc*, const uint8*>> ObjectRefFragments;
		ObjectRefFragments.Emplace(&Profile->Fragments[0], reinterpret_cast<const uint8*>(&ObjectFragment));
		ObjectRefFragments.Emplace(&Profile->Fragments[1], reinterpret_cast<const uint8*>(&ClassFragment));
		Proxy->WriteObjectRefs(ObjectRefFragments);

		AITEST_TRUE("A present fragment is expected to write its reference", Proxy->ReplicatedObjectRefs[0] == GetTransientPackage());
		AITEST_TRUE("The second fragment is expected to write the next slot", Proxy->ReplicatedObjectRefs[1] == UMassNetGenericProxy::StaticClass());

		ObjectRefFragments[0].Value = nullptr;
		Proxy->WriteObjectRefs(ObjectRefFragments);

		AITEST_NULL("An absent fragment is expected to clear its slot", Proxy->ReplicatedObjectRefs[0].Get());
		AITEST_TRUE("An absent fragment is expected to leave later slots at their own positions"
			, Proxy->ReplicatedObjectRefs[1] == UMassNetGenericProxy::StaticClass());

		Proxy->MarkAsGarbage();
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FObjectRef_AbsentFragmentClearsSlots, "System.Mass.IrisReplication.ProfileBuilder.ObjectRef.AbsentFragmentClearsSlots");

} // FMassNetProfileBuilderTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
