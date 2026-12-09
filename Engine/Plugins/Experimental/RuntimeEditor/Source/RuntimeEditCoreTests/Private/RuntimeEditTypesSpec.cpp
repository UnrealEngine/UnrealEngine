// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCoreTestTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Set.h"
#include "Misc/AutomationTest.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

namespace UE::RuntimeEdit::Test::Types
{
	const FName ProbeOperation("RuntimeEditTest.Probe");
	const TCHAR* const ProbePath = TEXT("/Game/RuntimeEditTest/Map.Map:PersistentLevel.Probe");
}

BEGIN_DEFINE_SPEC(FRuntimeEditTypesSpec, "RuntimeEdit.Core.Types", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FRuntimeEditTypesSpec)

void FRuntimeEditTypesSpec::Define()
{
	using namespace UE::RuntimeEdit;
	using namespace UE::RuntimeEdit::Test::Types;

	Describe(TEXT("FRuntimeEditTargetId"), [this]()
	{
		It(TEXT("names an object path in the Object domain"), [this]()
		{
			const FRuntimeEditTargetId Target = FRuntimeEditTargetId::MakeObjectPath(ProbePath);
			TestEqual(TEXT("Domain"), Target.Domain, TargetDomains::Object);
			TestEqual(TEXT("Id"), Target.Id, FString(ProbePath));
			TestTrue(TEXT("IsSet"), Target.IsSet());
		});

		It(TEXT("names an object by its path"), [this]()
		{
			const UPackage* Package = GetTransientPackage();
			const FRuntimeEditTargetId Target = FRuntimeEditTargetId::MakeObject(*Package);
			TestEqual(TEXT("Domain"), Target.Domain, TargetDomains::Object);
			TestEqual(TEXT("Id"), Target.Id, Package->GetPathName());
		});

		It(TEXT("is unset without a domain or without an id"), [this]()
		{
			TestFalse(TEXT("Default"), FRuntimeEditTargetId().IsSet());

			FRuntimeEditTargetId NoDomain;
			NoDomain.Id = ProbePath;
			TestFalse(TEXT("No domain"), NoDomain.IsSet());

			FRuntimeEditTargetId NoId;
			NoId.Domain = TargetDomains::Object;
			TestFalse(TEXT("No id"), NoId.IsSet());
		});

		It(TEXT("compares and hashes by domain and id"), [this]()
		{
			const FRuntimeEditTargetId First = FRuntimeEditTargetId::MakeObjectPath(ProbePath);
			const FRuntimeEditTargetId Same = FRuntimeEditTargetId::MakeObjectPath(ProbePath);
			FRuntimeEditTargetId OtherDomain = First;
			OtherDomain.Domain = FName("RuntimeEditTest.OtherDomain");
			const FRuntimeEditTargetId OtherId = FRuntimeEditTargetId::MakeObjectPath(FString(ProbePath) + TEXT("Other"));

			TestTrue(TEXT("Same domain and id are equal"), First == Same);
			TestEqual(TEXT("Same domain and id hash alike"), GetTypeHash(First), GetTypeHash(Same));
			TestFalse(TEXT("Another domain is not equal"), First == OtherDomain);
			TestFalse(TEXT("Another id is not equal"), First == OtherId);

			TSet<FRuntimeEditTargetId> Targets;
			Targets.Add(First);
			TestTrue(TEXT("Found in a set"), Targets.Contains(Same));
			TestFalse(TEXT("Another domain is not found"), Targets.Contains(OtherDomain));
			TestFalse(TEXT("Another id is not found"), Targets.Contains(OtherId));
		});
	});

	Describe(TEXT("FRuntimeEditBatch"), [this]()
	{
		It(TEXT("gives the batch and its edits new ids only where they are unset"), [this]()
		{
			FRuntimeEditBatch Batch;
			Batch.Edits.AddDefaulted(2);
			const FGuid PresetEditId = FGuid::NewGuid();
			Batch.Edits[1].EditId = PresetEditId;

			Batch.AssignMissingIds();

			TestTrue(TEXT("Batch id assigned"), Batch.BatchId.IsValid());
			TestTrue(TEXT("Unset edit id assigned"), Batch.Edits[0].EditId.IsValid());
			TestEqual(TEXT("Preset edit id kept"), Batch.Edits[1].EditId, PresetEditId);
			TestNotEqual(TEXT("Edit and batch ids differ"), Batch.Edits[0].EditId, Batch.BatchId);

			const FGuid FirstBatchId = Batch.BatchId;
			Batch.AssignMissingIds();
			TestEqual(TEXT("A second call keeps the batch id"), Batch.BatchId, FirstBatchId);
		});

		It(TEXT("makes a batch of one edit with its ids"), [this]()
		{
			FRuntimeEdit Edit;
			Edit.Operation = ProbeOperation;
			const FRuntimeEditBatch Batch = FRuntimeEditBatch::MakeSingle(MoveTemp(Edit));

			if (TestEqual(TEXT("One edit"), Batch.Edits.Num(), 1))
			{
				TestEqual(TEXT("Operation"), Batch.Edits[0].Operation, ProbeOperation);
				TestTrue(TEXT("Edit id"), Batch.Edits[0].EditId.IsValid());
			}
			TestTrue(TEXT("Batch id"), Batch.BatchId.IsValid());
		});

		It(TEXT("round-trips through serialization with its payload"), [this]()
		{
			FRuntimeEditCoreTestPayload Payload;
			Payload.Value = 42;

			FRuntimeEditBatch Batch;
			FRuntimeEdit& Edit = Batch.Edits.AddDefaulted_GetRef();
			Edit.Operation = ProbeOperation;
			Edit.Targets.Add(FRuntimeEditTargetId::MakeObjectPath(ProbePath));
			Edit.Payload = FInstancedStruct::Make(Payload);
			Batch.AssignMissingIds();

			TArray<uint8> Bytes;
			{
				FMemoryWriter Writer(Bytes);
				FObjectAndNameAsStringProxyArchive Archive(Writer, /*bInLoadIfFindFails*/ false);
				FRuntimeEditBatch::StaticStruct()->SerializeItem(Archive, &Batch, nullptr);
			}

			FRuntimeEditBatch Loaded;
			{
				FMemoryReader Reader(Bytes);
				FObjectAndNameAsStringProxyArchive Archive(Reader, /*bInLoadIfFindFails*/ false);
				FRuntimeEditBatch::StaticStruct()->SerializeItem(Archive, &Loaded, nullptr);
			}

			TestEqual(TEXT("Batch id"), Loaded.BatchId, Batch.BatchId);
			if (!TestEqual(TEXT("One edit"), Loaded.Edits.Num(), 1))
			{
				return;
			}

			const FRuntimeEdit& LoadedEdit = Loaded.Edits[0];
			TestEqual(TEXT("Operation"), LoadedEdit.Operation, ProbeOperation);
			TestEqual(TEXT("Edit id"), LoadedEdit.EditId, Edit.EditId);
			TestTrue(TEXT("Targets"), LoadedEdit.Targets == Edit.Targets);

			const FRuntimeEditCoreTestPayload* LoadedPayload = LoadedEdit.Payload.GetPtr<FRuntimeEditCoreTestPayload>();
			if (TestNotNull(TEXT("Payload type"), LoadedPayload))
			{
				TestEqual(TEXT("Payload value"), LoadedPayload->Value, 42);
			}
		});
	});

	Describe(TEXT("ERuntimeEditOrigin"), [this]()
	{
		It(TEXT("is unset on a requester until the host sets it"), [this]()
		{
			TestEqual(TEXT("Default origin"), FRuntimeEditRequester().Origin, ERuntimeEditOrigin::Unset);
		});

		It(TEXT("leaves a requester's AI flag, approval and ids unset until the host sets them"), [this]()
		{
			const FRuntimeEditRequester Requester = FRuntimeEditRequester();
			TestFalse(TEXT("Not by an AI"), Requester.bRequestedByAI);
			TestFalse(TEXT("Not approved"), Requester.bApprovedByRequester);
			TestTrue(TEXT("No accountable id"), Requester.AccountableId.IsEmpty());
			TestTrue(TEXT("No approval id"), Requester.ApprovalId.IsEmpty());
			TestTrue(TEXT("No tool call id"), Requester.ToolCallId.IsEmpty());
		});

		It(TEXT("has a name for each origin"), [this]()
		{
			TestEqual(TEXT("Unset"), FString(LexToString(ERuntimeEditOrigin::Unset)), FString(TEXT("Unset")));
			TestEqual(TEXT("PlayerConnection"), FString(LexToString(ERuntimeEditOrigin::PlayerConnection)), FString(TEXT("PlayerConnection")));
			TestEqual(TEXT("EditorConnection"), FString(LexToString(ERuntimeEditOrigin::EditorConnection)), FString(TEXT("EditorConnection")));
			TestEqual(TEXT("System"), FString(LexToString(ERuntimeEditOrigin::System)), FString(TEXT("System")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
