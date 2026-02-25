// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGTestsCommon.h"

#include "PCGParamData.h"
#include "Data/PCGPointArrayData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include <catch2/catch_test_macros.hpp>

#include "Containers/StaticArray.h"
#include "TestHarness.h"
#include "Engine/Engine.h"

/**
 * Test metadata inheritance chain with pointer-based parenting through point data.
 * Creates PointData (5 pts, values 0-4) -> PointData2 inherits, adds pts 5-9 -> PointData3 inherits.
 * Verifies all 10 values are readable from PointData3.
 *
 * Note: The original automation test forced a GC run between setup and verification to test that
 * metadata chains survive parent object collection. This cannot be replicated in low-level Catch2 tests
 * because objects created through the test context are kept alive for the test duration.
 */
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::Inherit", "[PCG][Metadata]")
{
	const FName AttributeName = TEXT("MyAttr");

	UPCGPointArrayData* PointData = CreateData<UPCGPointArrayData>();
	PointData->SetNumPoints(5);
	UPCGMetadata* PointMetadata = PointData->MutableMetadata();
	FPCGMetadataAttribute<int32>* Attribute = PointMetadata->CreateAttribute<int32>(AttributeName, 0, true, false);

	TPCGValueRange<int64> MetadataEntryRange = PointData->GetMetadataEntryValueRange();
	for (int32 i = 0; i < PointData->GetNumPoints(); ++i)
	{
		PointMetadata->InitializeOnSet(MetadataEntryRange[i]);
		Attribute->SetValue(MetadataEntryRange[i], i);
	}

	UPCGPointArrayData* PointData2 = CreateData<UPCGPointArrayData>();
	UPCGMetadata* PointMetadata2 = PointData2->MutableMetadata();
	PointMetadata2->Initialize(PointMetadata);

	// Verify that the initialization inherited (pointer-based, no local entries)
	REQUIRE_EQUAL(PointMetadata2->GetLocalItemCount(), (int64)0);

	FPCGMetadataAttribute<int32>* Attribute2 = PointMetadata2->GetMutableTypedAttribute<int32>(AttributeName);
	REQUIRE_NOT_EQUAL(Attribute2, nullptr);

	UPCGBasePointData::SetPoints(PointData, PointData2, {}, /*bCopyAll=*/true);
	PointData2->SetNumPoints(10);

	TPCGValueRange<int64> MetadataEntryRange2 = PointData2->GetMetadataEntryValueRange();
	for (int32 i = PointData->GetNumPoints(); i < PointData2->GetNumPoints(); ++i)
	{
		PointMetadata2->InitializeOnSet(MetadataEntryRange2[i]);
		Attribute2->SetValue(MetadataEntryRange2[i], i);
	}

	UPCGPointArrayData* PointData3 = CreateData<UPCGPointArrayData>();
	UPCGMetadata* PointMetadata3 = PointData3->MutableMetadata();
	PointMetadata3->Initialize(PointMetadata2);

	REQUIRE_EQUAL(PointMetadata3->GetLocalItemCount(), (int64)0);

	UPCGBasePointData::SetPoints(PointData2, PointData3, {}, /*bCopyAll=*/true);

	REQUIRE_EQUAL(PointData2->GetNumPoints(), PointData3->GetNumPoints());

	// Verify that all the values are readable from the metadata
	const FPCGMetadataAttribute<int32>* Attribute3 = PointData3->ConstMetadata()->GetConstTypedAttribute<int32>(AttributeName);
	REQUIRE_NOT_EQUAL(Attribute3, nullptr);

	TConstPCGValueRange<int64> MetadataEntryRange3 = PointData3->GetConstMetadataEntryValueRange();
	for (int32 i = 0; i < PointData3->GetNumPoints(); ++i)
	{
		REQUIRE_EQUAL(Attribute3->GetValueFromItemKey(MetadataEntryRange3[i]), i);
	}
}

/**
 * Test metadata inheritance with copy-based parenting (InitializeAsCopy).
 * Same chain as Inherit, but PointData3 uses InitializeAsCopy instead of Initialize.
 * This means PointData3 gets its own copy of entries rather than pointing to a parent.
 */
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::InheritCopy", "[PCG][Metadata]")
{
	const FName AttributeName = TEXT("MyAttr");

	UPCGPointArrayData* PointData = CreateData<UPCGPointArrayData>();
	PointData->SetNumPoints(5);
	UPCGMetadata* PointMetadata = PointData->MutableMetadata();
	FPCGMetadataAttribute<int32>* Attribute = PointMetadata->CreateAttribute<int32>(AttributeName, 0, true, false);

	TPCGValueRange<int64> MetadataEntryRange = PointData->GetMetadataEntryValueRange();
	for (int32 i = 0; i < PointData->GetNumPoints(); ++i)
	{
		PointMetadata->InitializeOnSet(MetadataEntryRange[i]);
		Attribute->SetValue(MetadataEntryRange[i], i);
	}

	UPCGPointArrayData* PointData2 = CreateData<UPCGPointArrayData>();
	UPCGMetadata* PointMetadata2 = PointData2->MutableMetadata();
	PointMetadata2->Initialize(PointMetadata);

	// Verify that the initialization inherited (pointer-based, no local entries)
	REQUIRE_EQUAL(PointMetadata2->GetLocalItemCount(), (int64)0);

	FPCGMetadataAttribute<int32>* Attribute2 = PointMetadata2->GetMutableTypedAttribute<int32>(AttributeName);
	REQUIRE_NOT_EQUAL(Attribute2, nullptr);

	UPCGBasePointData::SetPoints(PointData, PointData2, {}, /*bCopyAll=*/true);
	PointData2->SetNumPoints(10);

	TPCGValueRange<int64> MetadataEntryRange2 = PointData2->GetMetadataEntryValueRange();
	for (int32 i = PointData->GetNumPoints(); i < PointData2->GetNumPoints(); ++i)
	{
		PointMetadata2->InitializeOnSet(MetadataEntryRange2[i]);
		Attribute2->SetValue(MetadataEntryRange2[i], i);
	}

	UPCGPointArrayData* PointData3 = CreateData<UPCGPointArrayData>();
	UPCGMetadata* PointMetadata3 = PointData3->MutableMetadata();
	PointMetadata3->InitializeAsCopy(FPCGMetadataInitializeParams(PointMetadata2));

	// Verify that the initialization made a copy (PointData2 had 5 local entries for indices 5-9)
	REQUIRE_EQUAL(PointMetadata3->GetLocalItemCount(), (int64)5);

	UPCGBasePointData::SetPoints(PointData2, PointData3, {}, /*bCopyAll=*/true);

	REQUIRE_EQUAL(PointData2->GetNumPoints(), PointData3->GetNumPoints());

	// Verify that all the values are readable from the metadata
	const FPCGMetadataAttribute<int32>* Attribute3 = PointData3->ConstMetadata()->GetConstTypedAttribute<int32>(AttributeName);
	REQUIRE_NOT_EQUAL(Attribute3, nullptr);

	TConstPCGValueRange<int64> MetadataEntryRange3 = PointData3->GetConstMetadataEntryValueRange();
	for (int32 i = 0; i < PointData3->GetNumPoints(); ++i)
	{
		REQUIRE_EQUAL(Attribute3->GetValueFromItemKey(MetadataEntryRange3[i]), i);
	}
}

/**
 * Test metadata inheritance with ParamData, which does not support pointer-based parenting.
 * Initialize always copies entries for ParamData.
 * Creates ParamData (5 entries, values 0-4) -> ParamData2 (copies + 5 more, values 0-9) -> ParamData3 (copies all 10).
 */
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::InheritWithNoParenting", "[PCG][Metadata]")
{
	const FName AttributeName = TEXT("MyAttr");

	UPCGParamData* ParamData = CreateData<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadata->CreateAttribute<int32>(AttributeName, 0, true, false);

	for (int32 i = 0; i < 5; ++i)
	{
		PCGMetadataEntryKey EntryKey = PCGInvalidEntryKey;
		ParamMetadata->InitializeOnSet(EntryKey);
		Attribute->SetValue(EntryKey, i);
	}

	UPCGParamData* ParamData2 = CreateData<UPCGParamData>();
	UPCGMetadata* ParamMetadata2 = ParamData2->MutableMetadata();
	ParamMetadata2->Initialize(ParamMetadata);

	// Verify that the initialization made a copy (ParamData doesn't support pointer-based parenting)
	REQUIRE_EQUAL(ParamMetadata2->GetLocalItemCount(), (int64)5);

	FPCGMetadataAttribute<int32>* Attribute2 = ParamMetadata2->GetMutableTypedAttribute<int32>(AttributeName);
	REQUIRE_NOT_EQUAL(Attribute2, nullptr);

	for (int32 i = 5; i < 10; ++i)
	{
		PCGMetadataEntryKey EntryKey = PCGInvalidEntryKey;
		ParamMetadata2->InitializeOnSet(EntryKey);
		Attribute2->SetValue(EntryKey, i);
	}

	UPCGParamData* ParamData3 = CreateData<UPCGParamData>();
	UPCGMetadata* ParamMetadata3 = ParamData3->MutableMetadata();
	ParamMetadata3->Initialize(ParamMetadata2);

	// Verify that the initialization made a copy
	REQUIRE_EQUAL(ParamMetadata3->GetLocalItemCount(), (int64)10);

	// Verify that all the values are readable from the metadata
	const FPCGMetadataAttribute<int32>* Attribute3 = ParamData3->ConstMetadata()->GetConstTypedAttribute<int32>(AttributeName);
	REQUIRE_NOT_EQUAL(Attribute3, nullptr);

	for (int32 i = 0; i < 10; ++i)
	{
		REQUIRE_EQUAL(Attribute3->GetValueFromItemKey(i), i);
	}
}

/**
 * Test that the Data metadata domain only supports a single entry.
 * Adding two entries via InitializeOnSet should produce an error and keep only one entry with the latest value.
 */
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::TwoAddEntryToData", "[PCG][Metadata]")
{
	const FName AttributeName = TEXT("MyAttr");

	UPCGParamData* ParamData = CreateData<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);
	REQUIRE_NOT_EQUAL(Attribute, nullptr);

	{
		PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bSuppressErrors=*/true);

		for (int32 i = 0; i < 2; ++i)
		{
			PCGMetadataEntryKey EntryKey = PCGInvalidEntryKey;
			ParamMetadataDomain->InitializeOnSet(EntryKey);
			Attribute->SetValue(EntryKey, i);
		}

		// Second InitializeOnSet should have produced a warning since Data domain only supports single entries
		REQUIRE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	}

	REQUIRE_EQUAL(ParamMetadataDomain->GetItemCountForChild(), (int64)1);
	REQUIRE_EQUAL(Attribute->GetValueFromItemKey(PCGFirstEntryKey), 1);
}

/**
 * Test that the Data metadata domain rejects bulk AddEntries and only keeps a single entry.
 */
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::AddEntriesToData", "[PCG][Metadata]")
{
	const FName AttributeName = TEXT("MyAttr");

	UPCGParamData* ParamData = CreateData<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);
	REQUIRE_NOT_EQUAL(Attribute, nullptr);

	{
		PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bSuppressErrors=*/true);

		TStaticArray<PCGMetadataEntryKey, 2> ParentKeys = {PCGInvalidEntryKey, PCGInvalidEntryKey};
		TArray<PCGMetadataEntryKey> NewKeys = ParamMetadataDomain->AddEntries(ParentKeys);
		TStaticArray<int32, 2> Values = {5, 6};
		Attribute->SetValues(NewKeys, Values);

		REQUIRE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	}

	REQUIRE_EQUAL(ParamMetadataDomain->GetItemCountForChild(), (int64)1);
	REQUIRE_EQUAL(Attribute->GetValueFromItemKey(PCGFirstEntryKey), 6);
}

/**
 * Test that the Data metadata domain rejects AddEntriesInPlace and only keeps a single entry.
 */
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::AddEntriesInPlaceToData", "[PCG][Metadata]")
{
	const FName AttributeName = TEXT("MyAttr");

	UPCGParamData* ParamData = CreateData<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);
	REQUIRE_NOT_EQUAL(Attribute, nullptr);

	{
		PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bSuppressErrors=*/true);

		TStaticArray<PCGMetadataEntryKey, 2> Keys = {PCGInvalidEntryKey, PCGInvalidEntryKey};
		TStaticArray<PCGMetadataEntryKey*, 2> KeysPtr = {&Keys[0], &Keys[1]};

		ParamMetadataDomain->AddEntriesInPlace(KeysPtr);
		TStaticArray<int32, 2> Values = {5, 6};
		Attribute->SetValues(Keys, Values);

		REQUIRE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	}

	REQUIRE_EQUAL(ParamMetadataDomain->GetItemCountForChild(), (int64)1);
	REQUIRE_EQUAL(Attribute->GetValueFromItemKey(PCGFirstEntryKey), 6);
}

/**
 * Test that the Data metadata domain rejects delayed entries (AddEntryPlaceholder + AddDelayedEntries)
 * and only keeps a single entry.
 */
TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::Metadata::DelayedAddEntriesToData", "[PCG][Metadata]")
{
	const FName AttributeName = TEXT("MyAttr");

	UPCGParamData* ParamData = CreateData<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);
	REQUIRE_NOT_EQUAL(Attribute, nullptr);

	{
		PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bSuppressErrors=*/true);

		TArray<TTuple<PCGMetadataEntryKey, PCGMetadataEntryKey>> Mapping;
		TStaticArray<PCGMetadataEntryKey, 2> Keys;

		Keys[0] = ParamMetadataDomain->AddEntryPlaceholder();
		Mapping.Emplace(PCGInvalidEntryKey, Keys[0]);
		Keys[1] = ParamMetadataDomain->AddEntryPlaceholder();
		Mapping.Emplace(PCGInvalidEntryKey, Keys[1]);

		TStaticArray<int32, 2> Values = {5, 6};
		Attribute->SetValues(Keys, Values);

		ParamMetadataDomain->AddDelayedEntries(Mapping);

		// Both AddEntryPlaceholder (second call) and AddDelayedEntries should produce warnings
		REQUIRE(LogCapture.NbMessageReceived.Contains(ELogVerbosity::Warning));
	}

	REQUIRE_EQUAL(ParamMetadataDomain->GetItemCountForChild(), (int64)1);
	REQUIRE_EQUAL(Attribute->GetValueFromItemKey(PCGFirstEntryKey), 6);
}
