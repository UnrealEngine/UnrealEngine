// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGParamData.h"
#if WITH_EDITOR

#include "Tests/PCGTestsCommon.h"

#include "Data/PCGPointData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include "Engine/Engine.h"

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataTest_Inherit, FPCGTestBaseClass, "Plugins.PCG.Metadata.Inherit", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataTest_InheritCopy, FPCGTestBaseClass, "Plugins.PCG.Metadata.InheritCopy", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataTest_InheritWithNoParenting, FPCGTestBaseClass, "Plugins.PCG.Metadata.InheritWithNoParenting", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataTest_TwoAddEntryToGlobal, FPCGTestBaseClass, "Plugins.PCG.Metadata.TwoAddEntryToGlobal", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataTest_AddEntriesToGlobal, FPCGTestBaseClass, "Plugins.PCG.Metadata.AddEntriesToGlobal", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataTest_AddEntriesInPlaceToGlobal, FPCGTestBaseClass, "Plugins.PCG.Metadata.AddEntriesToGlobal", PCGTestsCommon::TestFlags)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGMetadataTest_DelayedAddEntriesToGlobal, FPCGTestBaseClass, "Plugins.PCG.Metadata.DelayedAddEntriesToGlobal", PCGTestsCommon::TestFlags)

bool FPCGMetadataTest_Inherit::RunTest(const FString& Parameters)
{
	const FName AttributeName = TEXT("MyAttr");
	
	UPCGPointData* PointData3 = nullptr;

	{
		TObjectPtr<UPCGPointData> PointData = NewObject<UPCGPointData>();
		TArray<FPCGPoint>& Points = PointData->GetMutablePoints();
		Points.SetNum(5);
		UPCGMetadata* PointMetadata = PointData->MutableMetadata();
		FPCGMetadataAttribute<int32>* Attribute = PointMetadata->CreateAttribute<int32>(AttributeName, 0, true, false);
	
		for (int32 i = 0 ; i < Points.Num(); ++i)
		{
			PointMetadata->InitializeOnSet(Points[i].MetadataEntry);
			Attribute->SetValue(Points[i].MetadataEntry, i);
		}
	
		TObjectPtr<UPCGPointData> PointData2 = NewObject<UPCGPointData>();
		UPCGMetadata* PointMetadata2 = PointData2->MutableMetadata();
		PointMetadata2->Initialize(PointMetadata);

		// Verify that the initialization inherited
		UTEST_EQUAL("Initialization inherited", PointMetadata2->GetLocalItemCount(), 0);

		FPCGMetadataAttribute<int32>* Attribute2 = PointMetadata2->GetMutableTypedAttribute<int32>(AttributeName);

		TArray<FPCGPoint>& Points2 = PointData2->GetMutablePoints();
		Points2 = Points;
		Points2.SetNum(10);
	
		for (int32 i = Points.Num() ; i < Points2.Num(); ++i)
		{
			PointMetadata2->InitializeOnSet(Points2[i].MetadataEntry);
			Attribute2->SetValue(Points2[i].MetadataEntry, i);
		}
		
		PointData3 = NewObject<UPCGPointData>();
		UPCGMetadata* PointMetadata3 = PointData3->MutableMetadata();
		PointMetadata3->Initialize(PointMetadata2);

		UTEST_EQUAL("Initialization inherited", PointMetadata3->GetLocalItemCount(), 0);
		
		PointData3->GetMutablePoints() = Points2;
	}

	// Force a GC run
	if (ensure(GEngine))
	{
		GEngine->ForceGarbageCollection(/*bFullPurge=*/true);
	}

	// Verify that all the values are readable from the metadata
	check(PointData3);
	const TArray<FPCGPoint>& Points3 = PointData3->GetPoints();
	const FPCGMetadataAttribute<int32>* Attribute = PointData3->ConstMetadata()->GetConstTypedAttribute<int32>(AttributeName);
	UTEST_NOT_NULL("Attribute exists", Attribute);
	check(Attribute);
	
	for (int32 i = 0; i < Points3.Num(); ++i)
	{
		UTEST_EQUAL("Values are the same", Attribute->GetValueFromItemKey(Points3[i].MetadataEntry), i);
	}
	
	return true;
}

bool FPCGMetadataTest_InheritCopy::RunTest(const FString& Parameters)
{
	const FName AttributeName = TEXT("MyAttr");
	
	UPCGPointData* PointData3 = nullptr;

	{
		TObjectPtr<UPCGPointData> PointData = NewObject<UPCGPointData>();
		TArray<FPCGPoint>& Points = PointData->GetMutablePoints();
		Points.SetNum(5);
		UPCGMetadata* PointMetadata = PointData->MutableMetadata();
		FPCGMetadataAttribute<int32>* Attribute = PointMetadata->CreateAttribute<int32>(AttributeName, 0, true, false);
	
		for (int32 i = 0 ; i < Points.Num(); ++i)
		{
			PointMetadata->InitializeOnSet(Points[i].MetadataEntry);
			Attribute->SetValue(Points[i].MetadataEntry, i);
		}
	
		TObjectPtr<UPCGPointData> PointData2 = NewObject<UPCGPointData>();
		UPCGMetadata* PointMetadata2 = PointData2->MutableMetadata();
		PointMetadata2->Initialize(PointMetadata);

		// Verify that the initialization inherited
		UTEST_EQUAL("Initialization inherited", PointMetadata2->GetLocalItemCount(), 0);

		FPCGMetadataAttribute<int32>* Attribute2 = PointMetadata2->GetMutableTypedAttribute<int32>(AttributeName);

		TArray<FPCGPoint>& Points2 = PointData2->GetMutablePoints();
		Points2 = Points;
		Points2.SetNum(10);
	
		for (int32 i = Points.Num() ; i < Points2.Num(); ++i)
		{
			PointMetadata2->InitializeOnSet(Points2[i].MetadataEntry);
			Attribute2->SetValue(Points2[i].MetadataEntry, i);
		}
		
		PointData3 = NewObject<UPCGPointData>();
		UPCGMetadata* PointMetadata3 = PointData3->MutableMetadata();
		PointMetadata3->InitializeAsCopy(FPCGMetadataInitializeParams(PointMetadata2));

		// Verify that the initialization made a copy
		UTEST_EQUAL("Initialization made a copy", PointMetadata3->GetLocalItemCount(), 5);
		
		PointData3->GetMutablePoints() = Points2;
	}

	// Force a GC run
	if (ensure(GEngine))
	{
		GEngine->ForceGarbageCollection(/*bFullPurge=*/true);
	}

	// Verify that all the values are readable from the metadata
	check(PointData3);
	const TArray<FPCGPoint>& Points3 = PointData3->GetPoints();
	const FPCGMetadataAttribute<int32>* Attribute = PointData3->ConstMetadata()->GetConstTypedAttribute<int32>(AttributeName);
	UTEST_NOT_NULL("Attribute exists", Attribute);
	check(Attribute);
	
	for (int32 i = 0; i < Points3.Num(); ++i)
	{
		UTEST_EQUAL("Values are the same", Attribute->GetValueFromItemKey(Points3[i].MetadataEntry), i);
	}
	
	return true;
}

bool FPCGMetadataTest_InheritWithNoParenting::RunTest(const FString& Parameters)
{
	const FName AttributeName = TEXT("MyAttr");
	
	UPCGParamData* ParamData3 = nullptr;

	{
		TObjectPtr<UPCGParamData> ParamData = NewObject<UPCGParamData>();
		UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
		FPCGMetadataAttribute<int32>* Attribute = ParamMetadata->CreateAttribute<int32>(AttributeName, 0, true, false);
	
		for (int32 i = 0 ; i < 5; ++i)
		{
			PCGMetadataEntryKey EntryKey = PCGInvalidEntryKey;
			ParamMetadata->InitializeOnSet(EntryKey);
			Attribute->SetValue(EntryKey, i);
		}
	
		TObjectPtr<UPCGParamData> ParamData2 = NewObject<UPCGParamData>();
		UPCGMetadata* ParamMetadata2 = ParamData2->MutableMetadata();
		ParamMetadata2->Initialize(ParamMetadata);

		// Verify that the initialization made a copy
		UTEST_EQUAL("Initialization made a copy", ParamMetadata2->GetLocalItemCount(), 5);

		FPCGMetadataAttribute<int32>* Attribute2 = ParamMetadata2->GetMutableTypedAttribute<int32>(AttributeName);
	
		for (int32 i = 5 ; i < 10; ++i)
		{
			PCGMetadataEntryKey EntryKey = PCGInvalidEntryKey;
			ParamMetadata2->InitializeOnSet(EntryKey);
			Attribute2->SetValue(EntryKey, i);
		}
		
		ParamData3 = NewObject<UPCGParamData>();
		UPCGMetadata* ParamMetadata3 = ParamData3->MutableMetadata();
		ParamMetadata3->Initialize(ParamMetadata2);

		// Verify that the initialization made a copy
		UTEST_EQUAL("Initialization made a copy", ParamMetadata3->GetLocalItemCount(), 10);
	}

	// Force a GC run
	if (ensure(GEngine))
	{
		GEngine->ForceGarbageCollection(/*bFullPurge=*/true);
	}

	// Verify that all the values are readable from the metadata
	check(ParamData3);
	const FPCGMetadataAttribute<int32>* Attribute = ParamData3->ConstMetadata()->GetConstTypedAttribute<int32>(AttributeName);
	UTEST_NOT_NULL("Attribute exists", Attribute);
	check(Attribute);
	
	for (int32 i = 0; i < 10; ++i)
	{
		UTEST_EQUAL("Values are the same", Attribute->GetValueFromItemKey(i), i);
	}
	
	return true;
}

bool FPCGMetadataTest_TwoAddEntryToGlobal::RunTest(const FString& Parameters)
{
	const FName AttributeName = TEXT("MyAttr");
	
	TObjectPtr<UPCGParamData> ParamData = NewObject<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);

	AddExpectedError(TEXT("Try to add an entry to a domain (Data) that doesn't support multi entries. Will always return 0."), EAutomationExpectedErrorFlags::MatchType::Exact, 1, /*bIsRegex=*/false);

	for (int32 i = 0 ; i < 2; ++i)
	{
		PCGMetadataEntryKey EntryKey = PCGInvalidEntryKey;
		ParamMetadataDomain->InitializeOnSet(EntryKey);
		Attribute->SetValue(EntryKey, i);
	}

	UTEST_EQUAL("Just have a single entry", ParamMetadataDomain->GetItemCountForChild(), 1);
	UTEST_EQUAL("Entry has the latest value", Attribute->GetValueFromItemKey(PCGMetadataEntryKey(0)), 1);
	
	return true;
}

bool FPCGMetadataTest_AddEntriesToGlobal::RunTest(const FString& Parameters)
{
	const FName AttributeName = TEXT("MyAttr");
	
	TObjectPtr<UPCGParamData> ParamData = NewObject<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);

	AddExpectedError(TEXT("Try to add multiple entries to a metadata domain that don't support it (Data). Will always return 0."), EAutomationExpectedErrorFlags::MatchType::Exact, 1, /*bIsRegex=*/false);

	TStaticArray<PCGMetadataEntryKey, 2> ParentKeys = {PCGInvalidEntryKey, PCGInvalidEntryKey};
	TArray<PCGMetadataEntryKey> NewKeys = ParamMetadataDomain->AddEntries(ParentKeys);
	TStaticArray<int32, 2> Values = {5, 6};
	Attribute->SetValues(NewKeys, Values);

	UTEST_EQUAL("Just have a single entry", ParamMetadataDomain->GetItemCountForChild(), 1);
	UTEST_EQUAL("Entry has the latest value", Attribute->GetValueFromItemKey(PCGMetadataEntryKey(0)), Values[1]);
	
	return true;
}

bool FPCGMetadataTest_AddEntriesInPlaceToGlobal::RunTest(const FString& Parameters)
{
	const FName AttributeName = TEXT("MyAttr");
	
	TObjectPtr<UPCGParamData> ParamData = NewObject<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);

	AddExpectedError(TEXT("Try to add multiple entries to a metadata domain that don't support it (Data). Will always return 0."), EAutomationExpectedErrorFlags::MatchType::Exact, 1, /*bIsRegex=*/false);

	TStaticArray<PCGMetadataEntryKey, 2> Keys = {PCGInvalidEntryKey, PCGInvalidEntryKey};
	TStaticArray<PCGMetadataEntryKey*, 2> KeysPtr = {&Keys[0], &Keys[1]};
	
	ParamMetadataDomain->AddEntriesInPlace(KeysPtr);
	TStaticArray<int32, 2> Values = {5, 6};
	Attribute->SetValues(Keys, Values);

	UTEST_EQUAL("Just have a single entry", ParamMetadataDomain->GetItemCountForChild(), 1);
	UTEST_EQUAL("Entry has the latest value", Attribute->GetValueFromItemKey(PCGMetadataEntryKey(0)), Values[1]);
	
	return true;
}

bool FPCGMetadataTest_DelayedAddEntriesToGlobal::RunTest(const FString& Parameters)
{
	const FName AttributeName = TEXT("MyAttr");
	
	TObjectPtr<UPCGParamData> ParamData = NewObject<UPCGParamData>();
	UPCGMetadata* ParamMetadata = ParamData->MutableMetadata();
	FPCGMetadataDomain* ParamMetadataDomain = ParamMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
	FPCGMetadataAttribute<int32>* Attribute = ParamMetadataDomain->CreateAttribute<int32>(AttributeName, 0, false, false);

	AddExpectedError(TEXT("Try to add an entry to a domain (Data) that doesn't support multi entries. Will always return 0."), EAutomationExpectedErrorFlags::MatchType::Exact, 1, /*bIsRegex=*/false);

	TArray<TTuple<PCGMetadataEntryKey, PCGMetadataEntryKey>> Mapping;
	TStaticArray<PCGMetadataEntryKey, 2> Keys;

	Keys[0] = ParamMetadataDomain->AddEntryPlaceholder();
	Mapping.Emplace(PCGInvalidEntryKey, Keys[0]);
	Keys[1] = ParamMetadataDomain->AddEntryPlaceholder();
	Mapping.Emplace(PCGInvalidEntryKey, Keys[1]);

	TStaticArray<int32, 2> Values = {5, 6};
	Attribute->SetValues(Keys, Values);
	
	AddExpectedError(TEXT("Try to add multiple entries to a metadata domain that don't support it (Data). Will always return 0."), EAutomationExpectedErrorFlags::MatchType::Exact, 1, /*bIsRegex=*/false);
	ParamMetadataDomain->AddDelayedEntries(Mapping);

	UTEST_EQUAL("Just have a single entry", ParamMetadataDomain->GetItemCountForChild(), 1);
	UTEST_EQUAL("Entry has the latest value", Attribute->GetValueFromItemKey(PCGMetadataEntryKey(0)), Values[1]);
	
	return true;
}

#endif // WITH_EDITOR