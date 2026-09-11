// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"

#include "ToolsetRegistry/TransactionBufferOverride.h"

#include "AIAssistantTestFlags.h"
#include "AIAssistantTestObject.h"
#include "AIAssistantTransactionBufferManager.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

BEGIN_DEFINE_SPEC(FAIAssistantTransactionBufferManagerTest,
	"AIAssistant.Assistant.TransactionBufferManager",
	AIAssistantTest::Flags)
	FName TestBufferName;
	FName TestBufferName2;
END_DEFINE_SPEC(FAIAssistantTransactionBufferManagerTest)

void FAIAssistantTransactionBufferManagerTest::Define()
{
	if (!GEditor)
	{
		AddInfo(TEXT("Test skipped: No GEditor available."));
		return;
	}

	BeforeEach([this]
		{
			TestBufferName = TEXT("TestBuffer");
			TestBufferName2 = TEXT("TestBuffer2");
		});

	AfterEach([this]
		{
			// Clean up any buffers created during tests
			FTransactionBufferManager::Shutdown();
		});

	Describe("GetTransactionBuffer", [this]
		{
			It("returns nullptr when buffer doesn't exist", [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetTransactionBuffer(TestBufferName);
					TestNull(TEXT("Buffer should be nullptr for non-existent name"), Buffer.Get());
				});

			It("returns existing buffer after creation", [this]
				{
					FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetTransactionBuffer(TestBufferName);
					TestNotNull(TEXT("Buffer should be returned after creation"), Buffer.Get());
				});

			It("returns the same buffer for the same name", [this]
				{
					TObjectPtr<UTransBuffer> Buffer1 =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TObjectPtr<UTransBuffer> Buffer2 =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TestTrue(
						TEXT("Same buffer should be returned"),
						Buffer1.Get() == Buffer2.Get());
				});
		});

	Describe("GetOrCreateTransactionBuffer", [this]
		{
			It("creates a new buffer when one doesn't exist", [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TestNotNull(TEXT("Buffer should be created"), Buffer.Get());
				});

			It("returns the same buffer for the same name", [this]
				{
					TObjectPtr<UTransBuffer> Buffer1 =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TObjectPtr<UTransBuffer> Buffer2 =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TestTrue(
						TEXT("Same buffer should be returned"),
						Buffer1.Get() == Buffer2.Get());
				});

			It("returns different buffers for different names", [this]
				{
					TObjectPtr<UTransBuffer> Buffer1 =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TObjectPtr<UTransBuffer> Buffer2 =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName2);
					TestTrue(
						TEXT("Different buffers should be returned for different names"),
						Buffer1.Get() != Buffer2.Get());
				});
		});

	Describe("DestroyTransactionBuffer", [this]
		{
			It("returns false when buffer doesn't exist", [this]
				{
					const bool bResult = FTransactionBufferManager::DestroyTransactionBuffer(
						TEXT("NonExistentBuffer"));
					TestFalse(TEXT("Should return false for non-existent buffer"), bResult);
				});

			It("returns true when buffer is destroyed successfully", [this]
				{
					FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					const bool bResult =
						FTransactionBufferManager::DestroyTransactionBuffer(TestBufferName);
					TestTrue(TEXT("Should return true when buffer is destroyed"), bResult);
				});

			It("removes buffer from registry after destruction", [this]
				{
					TObjectPtr<UTransBuffer> OriginalBuffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					FTransactionBufferManager::DestroyTransactionBuffer(TestBufferName);
					TObjectPtr<UTransBuffer> NewBuffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TestTrue(
						TEXT("New buffer should be created after destruction"),
						OriginalBuffer.Get() != NewBuffer.Get());
				});

			It("cannot destroy buffer that is currently active as override", [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);

					AddExpectedMessage(
						TEXT("while it is active as override"),
						ELogVerbosity::Type::Warning,
						EAutomationExpectedMessageFlags::Contains, 1, true);

					const UE::ToolsetRegistry::FTransactionBufferOverride CaptureOverride(
						Buffer.Get());
					const bool bResult =
						FTransactionBufferManager::DestroyTransactionBuffer(TestBufferName);
					TestFalse(
						TEXT("Should return false when trying to destroy active override buffer"),
						bResult);
				});
		});

	Describe("Shutdown", [this]
		{
			It("clears all registered buffers", [this]
				{
					FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName2);
					FTransactionBufferManager::Shutdown();

					// After shutdown, getting a buffer should return nullptr
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetTransactionBuffer(TestBufferName);
					TestNull(
						TEXT("Buffer should be cleared after shutdown"),
						Buffer.Get());
				});

		});

	Describe("GetFilenamesFromUndoStack", [this]
		{
			It("returns empty set when UndoStack is nullptr", [this]
				{
					TSet<FString> Filenames =
						FTransactionBufferManager::GetFilenamesFromUndoStack(nullptr);
					TestEqual(
						TEXT("Should return empty set for nullptr"),
						Filenames.Num(), 0);
				});

			It("returns empty set when UndoStack has no transactions", [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);
					TSet<FString> Filenames =
						FTransactionBufferManager::GetFilenamesFromUndoStack(Buffer);
					TestEqual(
						TEXT("Should return empty set for empty buffer"),
						Filenames.Num(), 0);
				});

			It("returns filenames from active transactions", [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);

					// Create a test object and record a transaction
					UPackage* TestPackage = NewObject<UPackage>(
						nullptr, TEXT("/Temp/AIAssistantTestPackage"), RF_Transient);
					UAIAssistantTestObject* TestObject = NewObject<UAIAssistantTestObject>(
						TestPackage, TEXT("TestObject"), RF_Transactional);

					// Begin a transaction on the buffer
					Buffer->Begin(TEXT("Test Transaction"), FText::GetEmpty());
					TestObject->Modify();
					TestObject->TestValue = 1;
					Buffer->End();

					TSet<FString> Filenames =
						FTransactionBufferManager::GetFilenamesFromUndoStack(Buffer);

					TestTrue(
						TEXT("Should contain the test package path"),
						Filenames.Contains(TEXT("/Temp/AIAssistantTestPackage")));
				});

			It("does not return filenames from undone transactions", [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);

					// Create a test object and record a transaction
					UPackage* TestPackage = NewObject<UPackage>(
						nullptr, TEXT("/Temp/AIAssistantUndoTestPackage"), RF_Transient);
					UAIAssistantTestObject* TestObject = NewObject<UAIAssistantTestObject>(
						TestPackage, TEXT("TestObject"), RF_Transactional);

					// Record a transaction
					Buffer->Begin(TEXT("Test Transaction"), FText::GetEmpty());
					TestObject->Modify();
					TestObject->TestValue = 1;
					Buffer->End();

					// Undo the transaction
					Buffer->Undo();

					TSet<FString> Filenames =
						FTransactionBufferManager::GetFilenamesFromUndoStack(Buffer);

					TestFalse(
						TEXT("Should not contain the undone package path"),
						Filenames.Contains(TEXT("/Temp/AIAssistantUndoTestPackage")));
				});

			It(TEXT("skips transactions below the start index"), [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);

					UPackage* Package1 = NewObject<UPackage>(
						nullptr, TEXT("/Temp/AIAssistantStartIndexPackage1"), RF_Transient);
					UAIAssistantTestObject* Object1 = NewObject<UAIAssistantTestObject>(
						Package1, TEXT("Object1"), RF_Transactional);
					UPackage* Package2 = NewObject<UPackage>(
						nullptr, TEXT("/Temp/AIAssistantStartIndexPackage2"), RF_Transient);
					UAIAssistantTestObject* Object2 = NewObject<UAIAssistantTestObject>(
						Package2, TEXT("Object2"), RF_Transactional);

					Buffer->Begin(TEXT("Transaction 1"), FText::GetEmpty());
					Object1->Modify();
					Object1->TestValue = 1;
					Buffer->End();

					Buffer->Begin(TEXT("Transaction 2"), FText::GetEmpty());
					Object2->Modify();
					Object2->TestValue = 2;
					Buffer->End();

					// StartIndex 1 skips the first (older) transaction.
					TSet<FString> FromIndexOne =
						FTransactionBufferManager::GetFilenamesFromUndoStack(Buffer, 1);
					TestFalse(
						TEXT("Excludes the package below StartIndex"),
						FromIndexOne.Contains(TEXT("/Temp/AIAssistantStartIndexPackage1")));
					TestTrue(
						TEXT("Includes the package at StartIndex"),
						FromIndexOne.Contains(TEXT("/Temp/AIAssistantStartIndexPackage2")));

					// StartIndex 0 includes both transactions.
					TSet<FString> FromIndexZero =
						FTransactionBufferManager::GetFilenamesFromUndoStack(Buffer, 0);
					TestTrue(
						TEXT("Zero includes the first package"),
						FromIndexZero.Contains(TEXT("/Temp/AIAssistantStartIndexPackage1")));
					TestTrue(
						TEXT("Zero includes the second package"),
						FromIndexZero.Contains(TEXT("/Temp/AIAssistantStartIndexPackage2")));
				});

			It(TEXT("clamps a negative StartIndex to zero"), [this]
				{
					TObjectPtr<UTransBuffer> Buffer =
						FTransactionBufferManager::GetOrCreateTransactionBuffer(TestBufferName);

					UPackage* TestPackage = NewObject<UPackage>(
						nullptr, TEXT("/Temp/AIAssistantClampTestPackage"), RF_Transient);
					UAIAssistantTestObject* TestObject = NewObject<UAIAssistantTestObject>(
						TestPackage, TEXT("TestObject"), RF_Transactional);

					Buffer->Begin(TEXT("Transaction"), FText::GetEmpty());
					TestObject->Modify();
					TestObject->TestValue = 1;
					Buffer->End();

					TSet<FString> Filenames =
						FTransactionBufferManager::GetFilenamesFromUndoStack(Buffer, -5);
					TestTrue(
						TEXT("Negative StartIndex behaves like zero"),
						Filenames.Contains(TEXT("/Temp/AIAssistantClampTestPackage")));
				});
		});
}

#endif  // WITH_DEV_AUTOMATION_TESTS