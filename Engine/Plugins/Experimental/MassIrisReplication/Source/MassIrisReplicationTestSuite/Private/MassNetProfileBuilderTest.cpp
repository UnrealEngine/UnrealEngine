// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "MassNetFragments.h"
#include "MassNetProfile.h"
#include "MassNetProfileBuilder.h"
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

struct FScan_NullFragmentType : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(nullptr);

		AITEST_NULL("Null fragment type is expected to produce an empty descriptor (no FragmentType)", Desc.FragmentType);
		AITEST_EQUAL("Null fragment type is expected to produce zero properties", Desc.Properties.Num(), 0);
		AITEST_NULL("Null fragment type is expected to produce no serializer", Desc.Serializer);
		AITEST_EQUAL("Null fragment type is expected to produce zero TotalFieldSize", static_cast<int32>(Desc.TotalFieldSize), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FScan_NullFragmentType, "System.Mass.IrisReplication.ProfileBuilder.ScanFragment.Null");


struct FScan_PODProperty : FAITestBase
{
	virtual bool InstantTest() override
	{
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(FTestFragment_Int::StaticStruct());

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
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(FTestFragment_Float::StaticStruct());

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

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(FTestFragment_Array::StaticStruct());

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
		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(FTestFragment_Large::StaticStruct());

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
		return FMassNetProfileBuilder::ScanFragment(Type);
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
		// Builder logs a Warning on empty composition; suppress so the test passes cleanly.
		GetTestRunner().AddExpectedErrorPlain(TEXT("No fragment types found in composition"), EAutomationExpectedErrorFlags::Contains, 1);

		FMassArchetypeCompositionDescriptor EmptyComposition;
		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(EmptyComposition);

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

		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(Composition);

		AITEST_NULL("Composition built from a no-UPROPERTY fragment is expected to produce no profile", Profile.Get());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBuild_PayloadlessCompositionIsNull, "System.Mass.IrisReplication.ProfileBuilder.Build.PayloadlessCompositionIsNull");


struct FBuild_FromArchetype : FExecutionTestBase
{
	virtual bool InstantTest() override
	{
		// Build an archetype with both Int (POD UPROPERTY) and Large (POD UPROPERTY fixed array)
		// fragments.
		UScriptStruct* FragmentTypes[] = { FTestFragment_Int::StaticStruct(), FTestFragment_Large::StaticStruct() };
		const FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(MakeArrayView(FragmentTypes, UE_ARRAY_COUNT(FragmentTypes)));
		const FMassArchetypeCompositionDescriptor Composition = EntityManager->GetArchetypeComposition(Archetype);

		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(Composition);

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

		const TSharedPtr<FMassNetReplicationProfile> Profile = FMassNetProfileBuilder::BuildFromComposition(Composition);
		AITEST_NOT_NULL("Expected a valid profile to inspect slot offsets", Profile.Get());
		if (!Profile.IsValid())
		{
			return false;
		}

		// Offsets must be monotonically non-decreasing and lie inside the slot.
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
// ReplicatedOnce + exclusions: INI-driven classifier
//-----------------------------------------------------------------------------

namespace ExclusionHelpers
{
	// Build an exclusions snapshot by hand (no global INI dependency). The runtime lookups key by
	// UScriptStruct::GetFName() / FProperty::GetFName(), so we populate the maps the same way -
	// the prefix-normalization in FMassNetReplicationExclusions::Parse is a parse-time concern that
	// does not apply to these directly-populated maps.
	FMassNetReplicationExclusions MakeReplicateOnce(const UScriptStruct* FragmentType, const TCHAR* PropertyName)
	{
		FMassNetReplicationExclusions Exclusions;
		Exclusions.ReplicateOnceByFragment.FindOrAdd(FragmentType->GetFName()).Add(FName(PropertyName));
		return Exclusions;
	}

	FMassNetReplicationExclusions MakeExcludedProperty(const UScriptStruct* FragmentType, const TCHAR* PropertyName)
	{
		FMassNetReplicationExclusions Exclusions;
		Exclusions.ExcludedPropsByFragment.FindOrAdd(FragmentType->GetFName()).Add(FName(PropertyName));
		return Exclusions;
	}

	FMassNetReplicationExclusions MakeExcludedFragment(const UScriptStruct* FragmentType)
	{
		FMassNetReplicationExclusions Exclusions;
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
		const FMassNetReplicationExclusions Exclusions = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(Type, Exclusions);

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
		const FMassNetReplicationExclusions Exclusions = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(Type, Exclusions);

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

		FMassNetFragmentFieldDesc AsPerFrame;
		AsPerFrame.FragmentType = Type;
		AsPerFrame.Properties.Add(Prop);
		AsPerFrame.TotalFieldSize = static_cast<uint32>(Prop->GetSize());

		FMassNetFragmentFieldDesc AsInitialOnly;
		AsInitialOnly.FragmentType = Type;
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

		const FMassNetReplicationExclusions WithReplicateOnce = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));
		const FMassNetReplicationExclusions WithoutReplicateOnce; // empty - all per-frame

		TArray<FMassNetFragmentFieldDesc> SetA;
		SetA.Add(FMassNetProfileBuilder::ScanFragment(Type, WithReplicateOnce));
		TArray<FMassNetFragmentFieldDesc> SetB;
		SetB.Add(FMassNetProfileBuilder::ScanFragment(Type, WithoutReplicateOnce));

		const FMassNetSchemaId IdA = FMassNetProfileBuilder::ComputeSchemaId(SetA);
		const FMassNetSchemaId IdB = FMassNetProfileBuilder::ComputeSchemaId(SetB);

		AITEST_NOT_EQUAL("Two different exclusion configs over the same fragment must produce distinct SchemaIds"
			, IdA, IdB);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_SchemaIdDiverges, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.SchemaIdDivergesOnConfig");


// Empty config == baseline: with no exclusions, every POD field stays per-frame and the
// initial-only set is empty. Proves the feature is purely additive - absent INI entries leave the
// pre-feature behavior unchanged.
struct FReplicatedOnce_EmptyConfigIsBaseline : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();
		const FMassNetReplicationExclusions Empty;

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(Type, Empty);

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
		const FMassNetReplicationExclusions Exclusions = ExclusionHelpers::MakeExcludedProperty(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(Type, Exclusions);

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
		const FMassNetReplicationExclusions Exclusions = ExclusionHelpers::MakeReplicateOnce(Type, TEXT("Cosmetic"));

		const FMassNetFragmentFieldDesc Desc = FMassNetProfileBuilder::ScanFragment(Type, Exclusions);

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

		const FMassNetReplicationExclusions Exclusions =
			ExclusionHelpers::MakeExcludedFragment(FTestFragment_Int::StaticStruct());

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

		const FMassNetReplicationExclusions Exclusions = ExclusionHelpers::MakeExcludedFragment(IntType);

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

		const FMassNetReplicationExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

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

		const FMassNetReplicationExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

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
		// The blank row below must produce exactly one "unset entry" warning.
		GetTestRunner().AddExpectedErrorPlain(TEXT("ExcludedFragments entry is unset"), EAutomationExpectedErrorFlags::Contains, 1);

		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();

		FInstancedStruct Picked;
		Picked.InitializeAs(Type);
		Settings->ExcludedFragments.Add(Picked);
		// A blank/unset row must be tolerated (warned + ignored) without affecting the picked entry.
		Settings->ExcludedFragments.Add(FInstancedStruct());

		const FMassNetReplicationExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		AITEST_TRUE("FInstancedStruct-picked fragment is expected to be excluded after Parse"
			, Parsed.IsFragmentExcluded(Type));
		// Pin path-keying specifically: the stored key must be the module-qualified path name, NOT the
		// short FName. This would fail under the old short-name keying, so it guards the C4 fix itself.
		AITEST_TRUE("ExcludedFragments is expected to be keyed by GetPathName()"
			, Parsed.ExcludedFragments.Contains(FName(*Type->GetPathName())));
		AITEST_FALSE("ExcludedFragments must NOT be keyed by the short FName"
			, Parsed.ExcludedFragments.Contains(Type->GetFName()));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseExcludedFragmentPicker, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseExcludedFragmentPicker");


// A property listed in BOTH ExcludedProperties and ReplicateOnceProperties: exclusion wins, and Parse
// emits one conflict warning. Authored in the prefix-less form so FragmentNameCandidates yields a single
// key (one warning, deterministic count).
struct FReplicatedOnce_ParseConflictWarns : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("BOTH ExcludedProperties and ReplicateOnceProperties"), EAutomationExpectedErrorFlags::Contains, 1);

		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();
		Settings->ExcludedProperties.Add(TEXT("ReplicatedOnceTestFragment_Mixed::Cosmetic"));
		Settings->ReplicateOnceProperties.Add(TEXT("ReplicatedOnceTestFragment_Mixed::Cosmetic"));

		const FMassNetReplicationExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("A conflicting property is expected to be EXCLUDED (exclusion wins)"
			, Parsed.IsPropertyExcluded(Type, CosmeticProp));
		AITEST_TRUE("The conflicting property is also recorded ReplicateOnce, but exclusion takes effect at scan time"
			, Parsed.IsPropertyReplicateOnce(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseConflictWarns, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseConflictWarns");


// Same conflict, authored in the PREFIXED form ("FReplicatedOnceTestFragment_Mixed::Cosmetic").
// FragmentNameCandidates expands it to two keys ({FReplicatedOnceTestFragment_Mixed,
// ReplicatedOnceTestFragment_Mixed}) in both maps; the conflict diagnostic must still warn exactly
// ONCE (de-duplicated on the prefix-stripped name), not twice. count==1 pins the dedup.
struct FReplicatedOnce_ParseConflictWarnsPrefixedDedup : FAITestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("BOTH ExcludedProperties and ReplicateOnceProperties"), EAutomationExpectedErrorFlags::Contains, 1);

		const UScriptStruct* Type = FReplicatedOnceTestFragment_Mixed::StaticStruct();

		UMassIrisReplicationSettings* Settings = NewObject<UMassIrisReplicationSettings>();
		Settings->ExcludedFragments.Empty();
		Settings->ExcludedProperties.Empty();
		Settings->ReplicateOnceProperties.Empty();
		Settings->ExcludedProperties.Add(TEXT("FReplicatedOnceTestFragment_Mixed::Cosmetic"));
		Settings->ReplicateOnceProperties.Add(TEXT("FReplicatedOnceTestFragment_Mixed::Cosmetic"));

		const FMassNetReplicationExclusions Parsed = FMassNetReplicationExclusions::Parse(*Settings);

		const FProperty* CosmeticProp = Type->FindPropertyByName(TEXT("Cosmetic"));
		AITEST_NOT_NULL("Expected to find the Cosmetic property by reflection", CosmeticProp);
		AITEST_TRUE("A conflicting property is expected to be EXCLUDED (exclusion wins)"
			, Parsed.IsPropertyExcluded(Type, CosmeticProp));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplicatedOnce_ParseConflictWarnsPrefixedDedup, "System.Mass.IrisReplication.ProfileBuilder.ReplicatedOnce.ParseConflictWarnsPrefixedDedup");

} // FMassNetProfileBuilderTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
