// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/TransactionCommon.h"
#include "Serialization/MemoryReader.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/UObjectSerializeContext.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::LoadingTests::SkipToEndOfExport
{
	/** Every object writes this after its properties. */
	constexpr uint8 PayloadByte = 0xA5;
	constexpr int32 PayloadSize = 64;

	void WritePayload(FArchive& Ar)
	{
		uint8 Payload[PayloadSize];
		FMemory::Memset(Payload, PayloadByte, PayloadSize);
		Ar.Serialize(Payload, PayloadSize);
	}

	bool ReadPayload(FArchive& Ar)
	{
		uint8 Payload[PayloadSize] = {};
		Ar.Serialize(Payload, PayloadSize);
		for (const uint8 Byte : Payload)
		{
			if (Byte != PayloadByte)
			{
				return false;
			}
		}
		return true;
	}

	/** Loading can run on other threads, so the counts are checked on the test's thread after the load. */
	struct FCounts
	{
		std::atomic<int32> Loads = 0;
		std::atomic<int32> WrongEnd = 0;
		std::atomic<int32> MovedForOtherObject = 0;
		std::atomic<int32> MovedOtherArchive = 0;
		std::atomic<int32> WrongPayload = 0;
	};
}

/** An object that a linker loads from its package can skip what is left of its own export, and nothing else. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_SkipToEndOfExport_Linker,
	TEXT("System.Engine.Loading.SkipToEndOfExport.Linker"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_SkipToEndOfExport_Linker::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::SkipToEndOfExport;

	// Bound before the scope saves the packages, when no load can call it. The scope unbinds it.
	FlushAsyncLoading();
	FCounts Counts;
	UAsyncLoadingTests_Shared::OnSerialize.BindLambda(
		[&Counts](FArchive& Ar, UAsyncLoadingTests_Shared* Object)
		{
			if (Ar.IsSaving())
			{
				WritePayload(Ar);
				return;
			}
			if (!Ar.IsLoading() || Object->IsTemplate())
			{
				return;
			}

			++Counts.Loads;
			const int64 Start = Ar.Tell();
			const int64 End = Start + PayloadSize;

			UE::CoreUObject::SkipToEndOfExport(Ar, Object->GetPackage());
			Counts.MovedForOtherObject += Ar.Tell() != Start;
			Ar.Seek(Start);

			const TArray<uint8> Bytes = { 1, 2, 3, 4, 5, 6, 7, 8 };
			FMemoryReader MemoryReader(Bytes);
			MemoryReader.Seek(2);
			UE::CoreUObject::SkipToEndOfExport(MemoryReader, Object);
			Counts.MovedOtherArchive += MemoryReader.Tell() != 2;

			UE::CoreUObject::SkipToEndOfExport(Ar, Object);
			Counts.WrongEnd += Ar.Tell() != End;
			// The loader doesn't accept an export that isn't read to its end
			Ar.Seek(End);
		});

	FLoadingTestsScope LoadingTestScope(this,
		[](FLoadingTestsScope& Scope)
		{
			// The import makes the loader read a second package, and the subobject a second export of the same one
			Scope.Object1->HardReference = Scope.Object2;
			Scope.Object1->HardReference2 = NewObject<UAsyncLoadingTests_Shared>(Scope.Object1, TEXT("Child"));
		});
	LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);

	TestEqual(TEXT("Loaded objects"), Counts.Loads.load(), 3);
	TestEqual(TEXT("Skips that don't end at the end of the export"), Counts.WrongEnd.load(), 0);
	TestEqual(TEXT("Skips for another object that move the archive"), Counts.MovedForOtherObject.load(), 0);
	TestEqual(TEXT("Skips in another archive that move it"), Counts.MovedOtherArchive.load(), 0);
	return true;
}

/** Duplication and undo read a loaded object from memory. The object still has its linker, but the archive isn't its export. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_SkipToEndOfExport_Memory,
	TEXT("System.Engine.Loading.SkipToEndOfExport.DuplicateAndTransaction"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_SkipToEndOfExport_Memory::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::SkipToEndOfExport;

	FLoadingTestsScope LoadingTestScope(this);
	LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);
	UAsyncLoadingTests_Shared* Object = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
	if (!Object)
	{
		AddError(TEXT("The object isn't loaded"));
		return false;
	}
	TestNotNull(TEXT("Linker of the loaded object"), Object->GetLinker());

	FCounts Counts;
	ON_SCOPE_EXIT { UAsyncLoadingTests_Shared::OnSerialize.Unbind(); };
	UAsyncLoadingTests_Shared::OnSerialize.BindLambda(
		[&Counts](FArchive& Ar, UAsyncLoadingTests_Shared* SerializedObject)
		{
			if (Ar.IsSaving())
			{
				UE::CoreUObject::SkipToEndOfExport(Ar, SerializedObject);
				WritePayload(Ar);
			}
			else if (Ar.IsLoading())
			{
				++Counts.Loads;
				UE::CoreUObject::SkipToEndOfExport(Ar, SerializedObject);
				Counts.WrongPayload += !ReadPayload(Ar);
			}
		});

	TestNotNull(TEXT("The duplicate"), DuplicateObject(Object, GetTransientPackage()));
	TestEqual(TEXT("Objects read while duplicating"), Counts.Loads.load(), 1);
	TestEqual(TEXT("Wrong values read while duplicating"), Counts.WrongPayload.load(), 0);

	UE::Transaction::FSerializedObject SerializedObject;
	{
		UE::Transaction::FSerializedObjectDataWriter Writer(SerializedObject);
		Object->Serialize(Writer);
	}
	UE::Transaction::FSerializedObjectDataReader Reader(SerializedObject);
	Object->Serialize(Reader);
	TestEqual(TEXT("Objects read by the transaction"), Counts.Loads.load(), 2);
	TestEqual(TEXT("Wrong values read by the transaction"), Counts.WrongPayload.load(), 0);
	TestEqual(TEXT("Position after the transaction"), Reader.Tell(), Reader.TotalSize());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
