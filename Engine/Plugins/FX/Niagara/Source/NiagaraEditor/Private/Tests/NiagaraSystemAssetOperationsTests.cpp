// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "EdGraphSchema_Niagara.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "NiagaraDataInterfaceTexture.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraExternalSystemEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptMergeManager.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraVariant.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraSystemAssetOperationsTests
{

struct FNotifications
{
	TArray<FName> Order;
	FName ObservedName;
	bool bInsideTransaction = true;
};

TSharedRef<FNotifications> Observe(const TSharedRef<FNiagaraEmitterHandleViewModel>& Handle)
{
	TSharedRef<FNotifications> Notifications = MakeShared<FNotifications>();
	Handle->OnPropertyChanged().AddLambda([Notifications]()
	{
		Notifications->Order.Add(TEXT("Property"));
		Notifications->bInsideTransaction &= GEditor->IsTransactionActive();
	});
	Handle->OnNameChanged().AddLambda([Notifications, WeakHandle = TWeakPtr<FNiagaraEmitterHandleViewModel>(Handle)]()
	{
		Notifications->Order.Add(TEXT("Name"));
		Notifications->ObservedName = WeakHandle.Pin()->GetName();
		Notifications->bInsideTransaction &= GEditor->IsTransactionActive();
	});
	return Notifications;
}

}

BEGIN_DEFINE_SPEC(FNiagaraSystemAssetOperationsSpec, "Niagara.Editor.AssetOperations.RenameEmitter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	TArray<TSharedRef<FNiagaraSystemViewModel>> Models;
	FGuid EmitterId;
	FName OriginalName;
	FDelegateHandle RenameDelegateHandle;

	TSharedRef<FNiagaraEmitterHandleViewModel> CreateView(UNiagaraSystem& InSystem)
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(InSystem, Options);
		Models.Add(Model);
		return Model->GetEmitterHandleViewModels()[0];
	}

	void CheckNotifications(const NiagaraSystemAssetOperationsTests::FNotifications& Notifications, FName ExpectedName)
	{
		TestEqual(TEXT("Property then name notification exactly once"), Notifications.Order, TArray<FName>({TEXT("Property"), TEXT("Name")}));
		TestEqual(TEXT("Listener sees renamed handle"), Notifications.ObservedName, ExpectedName);
		TestTrue(TEXT("Notifications run inside the transaction"), Notifications.bInsideTransaction);
	}
END_DEFINE_SPEC(FNiagaraSystemAssetOperationsSpec)

void FNiagaraSystemAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;
	using namespace NiagaraSystemAssetOperationsTests;

	BeforeEach([this]()
	{
		// Keep editor undo callbacks while isolating history from existing editor transactions.
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
		Emitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
		EmitterId = System->GetEmitterHandle(0).GetId();
		OriginalName = System->GetEmitterHandle(0).GetName();
	});

	AfterEach([this]()
	{
		OnEmitterRenamed().Remove(RenameDelegateHandle);
		RenameDelegateHandle.Reset();
		for (const TSharedRef<FNiagaraSystemViewModel>& Model : Models)
		{
			Model->GetSystem().KillAllActiveCompilations();
			Model->Cleanup();
		}
		Models.Empty();
		System->KillAllActiveCompilations();
		System.Reset();
		Emitter.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	It("Direct rename without a view is undoable", [this]()
	{
		TestTrue(TEXT("Direct rename succeeds"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("Renamed")));
		TestEqual(TEXT("One undo entry"), Transactions->GetQueueLength(), 1);
		TestEqual(TEXT("Asset has the requested name"), System->GetEmitterHandle(0).GetName(), FName(TEXT("Renamed")));
		TestTrue(TEXT("Direct rename can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores the name"), System->GetEmitterHandle(0).GetName(), OriginalName);
		TestTrue(TEXT("Direct rename can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("Redo restores the renamed value"), System->GetEmitterHandle(0).GetName(), FName(TEXT("Renamed")));
	});

	It("Direct rename notifies every matching view", [this]()
	{
		FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Emitter, Emitter->GetExposedVersion().VersionGuid);
		FName OtherName = System->GetEmitterHandle(1).GetName();
		TSharedRef<FNotifications> First = Observe(CreateView(*System));
		TSharedRef<FNotifications> OtherHandle = Observe(Models.Last()->GetEmitterHandleViewModels()[1]);
		TSharedRef<FNotifications> Second = Observe(CreateView(*System));
		TStrongObjectPtr<UNiagaraSystem> OtherSystem(DuplicateObject<UNiagaraSystem>(System.Get(), GetTransientPackage()));
		TestEqual(TEXT("Other system deliberately shares the handle ID"), OtherSystem->GetEmitterHandle(0).GetId(), EmitterId);
		TSharedRef<FNotifications> Other = Observe(CreateView(*OtherSystem));
		TestTrue(TEXT("Direct rename succeeds"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("Renamed")));
		CheckNotifications(*First, TEXT("Renamed"));
		CheckNotifications(*Second, TEXT("Renamed"));
		TestTrue(TEXT("Other handle receives no notification"), OtherHandle->Order.IsEmpty());
		TestEqual(TEXT("Other handle retains its name"), System->GetEmitterHandle(1).GetName(), OtherName);
		TestTrue(TEXT("Other system receives no notification"), Other->Order.IsEmpty());
		TestEqual(TEXT("Other system retains its name"), OtherSystem->GetEmitterHandle(0).GetName(), OriginalName);
	});

	It("Editor rename notifies once and supports undo redo", [this]()
	{
		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = CreateView(*System);
		TSharedRef<FNotifications> Notifications = Observe(Handle);
		Handle->SetName(TEXT("Renamed"));
		CheckNotifications(*Notifications, TEXT("Renamed"));
		TestEqual(TEXT("One undo entry from editor rename"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("Editor rename can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("View reflects undo"), Models[0]->GetEmitterHandleViewModelById(EmitterId)->GetName(), OriginalName);
		TestTrue(TEXT("Editor rename can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("View reflects redo"), Models[0]->GetEmitterHandleViewModelById(EmitterId)->GetName(), FName(TEXT("Renamed")));
	});

	It("Outer transaction groups multiple renames", [this]()
	{
		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = CreateView(*System);
		{
			FScopedTransaction Outer(NSLOCTEXT("NiagaraSystemAssetOperationsTests", "GroupedRename", "Configure effect"));
			TestTrue(TEXT("First rename succeeds"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("FirstName")));
			TestTrue(TEXT("Second rename succeeds"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("FinalName")));
		}
		TestEqual(TEXT("Outer scope produces one undo entry"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("Grouped renames can be undone"), GEditor->UndoTransaction());
		TestEqual(TEXT("One undo restores the original name"), Models[0]->GetEmitterHandleViewModelById(EmitterId)->GetName(), OriginalName);
		TestTrue(TEXT("Grouped renames can be redone"), GEditor->RedoTransaction());
		TestEqual(TEXT("One redo restores the final name"), Models[0]->GetEmitterHandleViewModelById(EmitterId)->GetName(), FName(TEXT("FinalName")));
	});

	It("Missing handles and exact names do not transact or notify", [this]()
	{
		int32 NotificationCount = 0;
		RenameDelegateHandle = OnEmitterRenamed().AddLambda([&NotificationCount](UNiagaraSystem&, FGuid) { ++NotificationCount; });
		TestFalse(TEXT("Missing handle is rejected"), RenameEmitter(*System, FNiagaraEmitterHandle(), TEXT("Renamed")));
		TestFalse(TEXT("Exact name is rejected"), RenameEmitter(*System, System->GetEmitterHandle(0), OriginalName));
		TestEqual(TEXT("No undo entry for rejected renames"), Transactions->GetQueueLength(), 0);
		TestEqual(TEXT("No event for rejected renames"), NotificationCount, 0);
		OnEmitterRenamed().Remove(RenameDelegateHandle);
	});

	It("A rename that changes only the number applies", [this]()
	{
		TestTrue(TEXT("Rename to Sparks_2"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("Sparks_2")));
		TestTrue(TEXT("Rename to Sparks_1"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("Sparks_1")));
		TestEqual(TEXT("The number changes"), System->GetEmitterHandle(0).GetName(), FName(TEXT("Sparks_1")));
		TestFalse(TEXT("The same numbered name is still rejected"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("Sparks_1")));
	});

	It("Refuses a name that clashes with another emitter's but for its number, saying why", [this]()
	{
		RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("Sparks_1"));
		const FGuid OtherId = AddStatelessEmitter(*System, TEXT("Fire"));
		const FNiagaraEmitterHandle* Other = System->GetEmitterHandles().FindByPredicate([OtherId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == OtherId; });
		if (!TestNotNull(TEXT("A second emitter"), Other))
		{
			return;
		}
		FText Reason;
		TestFalse(TEXT("Sparks_3 clashes with Sparks_1"), CanRenameEmitter(*System, *Other, TEXT("Sparks_3"), Reason));
		TestTrue(TEXT("Saying which emitter it clashes with"), Reason.ToString().Contains(TEXT("Sparks_1")));
		TestFalse(TEXT("So does plain Sparks"), CanRenameEmitter(*System, *Other, TEXT("Sparks"), Reason));
		TestFalse(TEXT("The rename is refused"), RenameEmitter(*System, *Other, TEXT("Sparks_3")));
		TestTrue(TEXT("Leaving the name"), Other->GetName() == FName(TEXT("Fire")));
		TestTrue(TEXT("Sparks001 does not clash"), CanRenameEmitter(*System, *Other, TEXT("Sparks001"), Reason));

		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = CreateView(*System);
		TestFalse(TEXT("The rename box refuses it too"), Handle->VerifyNameTextChanged(FText::FromString(TEXT("Fire_2")), Reason));
		TestTrue(TEXT("Showing why"), Reason.ToString().Contains(TEXT("Fire")));
	});

	It("Reserved namespaces and empty names are refused by every requested-name operation", [this]()
	{
		int32 NotificationCount = 0;
		RenameDelegateHandle = OnEmitterRenamed().AddLambda([&NotificationCount](UNiagaraSystem&, FGuid) { ++NotificationCount; });
		const int32 NumHandles = System->GetEmitterHandles().Num();
		for (const TCHAR* Refused : {TEXT("Particles"), TEXT("particles"), TEXT("System"), TEXT("Emitter"), TEXT("User"), TEXT("StackContext"), TEXT(""), TEXT("   "), TEXT("None")})
		{
			FText Reason;
			TestFalse(FString::Printf(TEXT("'%s' fails validation"), Refused), ValidateEmitterName(FString(Refused), Reason));
			TestFalse(FString::Printf(TEXT("'%s' gives a reason"), Refused), Reason.IsEmpty());
			TestFalse(FString::Printf(TEXT("'%s' rename is refused"), Refused), RenameEmitter(*System, System->GetEmitterHandle(0), FName(Refused)));
		}
		TestFalse(TEXT("Lightweight add refuses a reserved name"), AddStatelessEmitter(*System, TEXT("Particles")).IsValid());
		TestFalse(TEXT("Copy refuses a reserved name"), CopyEmitterHandle(*System, System->GetEmitterHandle(0), *System, TEXT("System")).IsValid());
		TestEqual(TEXT("Refused renames keep the name"), System->GetEmitterHandle(0).GetName(), OriginalName);
		TestEqual(TEXT("Refused adds add nothing"), System->GetEmitterHandles().Num(), NumHandles);
		TestEqual(TEXT("No undo entry for refused names"), Transactions->GetQueueLength(), 0);
		TestEqual(TEXT("No event for refused names"), NotificationCount, 0);
		OnEmitterRenamed().Remove(RenameDelegateHandle);

		FText Reason;
		TestTrue(TEXT("A name containing a namespace word is allowed"), ValidateEmitterName(FString(TEXT("ParticlesTrail")), Reason));
		TestTrue(TEXT("Lightweight add with no name still uses its default"), AddStatelessEmitter(*System, NAME_None).IsValid());
	});

	It("Names picked for the caller are never reserved", [this]()
	{
		FText Reason;
		TestEqual(TEXT("Allowed names are kept"), MakeAllowedEmitterName(TEXT("Dots")), FName(TEXT("Dots")));
		TestEqual(TEXT("Reserved names are suffixed"), MakeAllowedEmitterName(TEXT("System")), FName(TEXT("System_Emitter")));
		TestTrue(TEXT("An empty name gets an allowed default"), ValidateEmitterName(MakeAllowedEmitterName(NAME_None), Reason));
		TestTrue(TEXT("A maximum-length blank name gets an allowed default"), ValidateEmitterName(MakeAllowedEmitterName(FName(*FString::ChrN(NAME_SIZE - 1, TEXT(' ')))), Reason));

		System->GetEmitterHandles()[0].SetName(TEXT("System"), *System);
		const FGuid CopiedId = CopyEmitterHandle(*System, System->GetEmitterHandle(0), *System, NAME_None);
		const FNiagaraEmitterHandle* Copied = System->GetEmitterHandles().FindByPredicate([&CopiedId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == CopiedId; });
		TestTrue(TEXT("Copying a legacy reserved name without a request picks an allowed name"), Copied != nullptr && ValidateEmitterName(Copied->GetName(), Reason));

		TStrongObjectPtr<UNiagaraEmitter> ReservedAsset(DuplicateObject<UNiagaraEmitter>(Emitter.Get(), GetTransientPackage(), TEXT("Particles")));
		const FGuid AddedId = AddEmitter(*System, *ReservedAsset, ReservedAsset->GetExposedVersion().VersionGuid);
		const FNiagaraEmitterHandle* Added = System->GetEmitterHandles().FindByPredicate([&AddedId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == AddedId; });
		TestTrue(TEXT("Adding an emitter asset with a reserved name picks an allowed name"), Added != nullptr && ValidateEmitterName(Added->GetName(), Reason));

		const FGuid LightweightId = AddStatelessEmitter(*System, NAME_None);
		const FNiagaraEmitterHandle* Lightweight = System->GetEmitterHandles().FindByPredicate([&LightweightId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == LightweightId; });
		TestTrue(TEXT("A default lightweight name is allowed"), Lightweight != nullptr && ValidateEmitterName(Lightweight->GetName(), Reason));
	});

	It("Making a name unique never strips it back to a reserved one", [this]()
	{
		FText Reason;
		System->GetEmitterHandles()[0].SetName(TEXT("System001"), *System);

		const FGuid CopiedId = CopyEmitterHandle(*System, System->GetEmitterHandle(0), *System, TEXT("System001"));
		const FNiagaraEmitterHandle* Copied = System->GetEmitterHandles().FindByPredicate([&CopiedId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == CopiedId; });
		TestTrue(TEXT("Copy requesting a taken System001 picks an allowed name"), Copied != nullptr && ValidateEmitterName(Copied->GetName(), Reason));

		const FGuid LightweightId = AddStatelessEmitter(*System, TEXT("System001"));
		const FNiagaraEmitterHandle* Lightweight = System->GetEmitterHandles().FindByPredicate([&LightweightId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == LightweightId; });
		TestTrue(TEXT("Lightweight add requesting a taken System001 picks an allowed name"), Lightweight != nullptr && ValidateEmitterName(Lightweight->GetName(), Reason));

		TestFalse(TEXT("Renaming to a taken System001 is refused"), Lightweight != nullptr && CanRenameEmitter(*System, *Lightweight, TEXT("System001"), Reason));
		TestTrue(TEXT("Saying it clashes"), Reason.ToString().Contains(TEXT("clashes")));
	});

	It("A lightweight emitter added without defaults has its template but no spawn infos or renderers", [this]()
	{
		const UNiagaraStatelessEmitter* WithDefaults = nullptr;
		const UNiagaraStatelessEmitter* Bare = nullptr;
		const FGuid WithDefaultsId = AddStatelessEmitter(*System, TEXT("WithDefaults"));
		const FGuid BareId = AddStatelessEmitter(*System, TEXT("Bare"), true, false);
		for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
		{
			if (Handle.GetId() == WithDefaultsId)
			{
				WithDefaults = Handle.GetStatelessEmitter();
			}
			else if (Handle.GetId() == BareId)
			{
				Bare = Handle.GetStatelessEmitter();
			}
		}
		if (WithDefaults == nullptr || Bare == nullptr)
		{
			AddError(TEXT("Both lightweight adds make a lightweight emitter"));
			return;
		}
		TestEqual(TEXT("The default add seeds a spawn info"), WithDefaults->GetNumSpawnInfos(), 1);
		TestEqual(TEXT("The default add seeds a renderer"), WithDefaults->GetRenderers().Num(), 1);
		TestEqual(TEXT("Without defaults there is no spawn info"), Bare->GetNumSpawnInfos(), 0);
		TestEqual(TEXT("Without defaults there is no renderer"), Bare->GetRenderers().Num(), 0);
		TestEqual(TEXT("Both have the same template"), Bare->GetEmitterTemplate(), WithDefaults->GetEmitterTemplate());
		TestNotNull(TEXT("Without defaults it still has a template"), Bare->GetEmitterTemplate());
	});

	It("Numbered names are judged by their plain name", [this]()
	{
		FText Reason;
		TestFalse(TEXT("System_0 fails validation as a name"), ValidateEmitterName(FName(TEXT("System_0")), Reason));
		TestFalse(TEXT("Particles_3 fails validation as text"), ValidateEmitterName(FString(TEXT("Particles_3")), Reason));
		TestFalse(TEXT("None_0 fails validation"), ValidateEmitterName(FName(TEXT("None_0")), Reason));
		TestFalse(TEXT("System_0_0 fails validation"), ValidateEmitterName(FName(TEXT("System_0_0")), Reason));
		TestFalse(TEXT("None_0_0 fails validation"), ValidateEmitterName(FString(TEXT("None_0_0")), Reason));
		TestFalse(TEXT("A blank name with a number fails validation as text"), ValidateEmitterName(FString(TEXT("   _0")), Reason));
		TestFalse(TEXT("A blank name with a number fails validation as a name"), ValidateEmitterName(FName(TEXT("   _0")), Reason));
		TestTrue(TEXT("Sparks_0 passes validation"), ValidateEmitterName(FName(TEXT("Sparks_0")), Reason));

		const int32 NumHandles = System->GetEmitterHandles().Num();
		TestFalse(TEXT("Lightweight add refuses System_0"), AddStatelessEmitter(*System, TEXT("System_0")).IsValid());
		TestFalse(TEXT("Copy refuses None_0"), CopyEmitterHandle(*System, System->GetEmitterHandle(0), *System, TEXT("None_0")).IsValid());
		TestFalse(TEXT("Lightweight add refuses a blank name with a number"), AddStatelessEmitter(*System, TEXT("   _0")).IsValid());
		TestFalse(TEXT("Lightweight add refuses System_0_0"), AddStatelessEmitter(*System, TEXT("System_0_0")).IsValid());
		TestFalse(TEXT("Copy refuses a blank name with a number"), CopyEmitterHandle(*System, System->GetEmitterHandle(0), *System, TEXT("   _0")).IsValid());
		TestEqual(TEXT("Refused numbered names add nothing"), System->GetEmitterHandles().Num(), NumHandles);

		TStrongObjectPtr<UNiagaraEmitter> NumberedAsset(DuplicateObject<UNiagaraEmitter>(Emitter.Get(), GetTransientPackage(), TEXT("System_0")));
		const FGuid AddedId = AddEmitter(*System, *NumberedAsset, NumberedAsset->GetExposedVersion().VersionGuid);
		const FNiagaraEmitterHandle* Added = System->GetEmitterHandles().FindByPredicate([&AddedId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == AddedId; });
		TestTrue(TEXT("Adding an asset named System_0 picks an allowed name"), Added != nullptr && ValidateEmitterName(Added->GetName(), Reason));

		TStrongObjectPtr<UNiagaraEmitter> NestedAsset(DuplicateObject<UNiagaraEmitter>(Emitter.Get(), GetTransientPackage(), TEXT("System_0_0")));
		const FGuid NestedId = AddEmitter(*System, *NestedAsset, NestedAsset->GetExposedVersion().VersionGuid);
		const FNiagaraEmitterHandle* Nested = System->GetEmitterHandles().FindByPredicate([&NestedId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == NestedId; });
		TestTrue(TEXT("Adding an asset named System_0_0 picks an allowed name"), Nested != nullptr && ValidateEmitterName(Nested->GetName(), Reason));
	});

	It("A lightweight emitter's name matches its handle when the object name is taken", [this]()
	{
		// An object already holding the name makes the add number it, which the handle drops.
		NewObject<UNiagaraEmitter>(System.Get(), TEXT("Lightweight"));
		const FGuid LightweightId = AddStatelessEmitter(*System, NAME_None);
		const FNiagaraEmitterHandle* Lightweight = System->GetEmitterHandles().FindByPredicate([&LightweightId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == LightweightId; });
		if (TestNotNull(TEXT("Lightweight handle added"), Lightweight) && TestNotNull(TEXT("Handle has a stateless emitter"), Lightweight->GetStatelessEmitter()))
		{
			TestEqual(TEXT("Stateless emitter name matches the handle"), Lightweight->GetStatelessEmitter()->GetUniqueEmitterName(), Lightweight->GetName().ToString());
		}
	});

	It("External add re-checks the unique name", [this]()
	{
		System->GetEmitterHandles()[0].SetName(TEXT("System001"), *System);
		FNiagaraExternalEditContext Context(System.Get());
		FNiagaraExt_EmitterTopology Topology;
		UNiagaraExternalEditUtilities::AddEmitter(Emitter.Get(), TEXT("System001"), Topology, Context);
		TestEqual(TEXT("External add adds one handle"), System->GetEmitterHandles().Num(), 2);
		FText Reason;
		for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
		{
			TestTrue(FString::Printf(TEXT("'%s' is an allowed name"), *Handle.GetName().ToString()), ValidateEmitterName(Handle.GetName(), Reason));
		}
	});

	It("The editor's name check uses the shared rule", [this]()
	{
		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = CreateView(*System);
		FText Message;
		TestFalse(TEXT("UI refuses System, which its old list allowed"), Handle->VerifyNameTextChanged(FText::FromString(TEXT("System")), Message));
		TestFalse(TEXT("UI refuses an empty name"), Handle->VerifyNameTextChanged(FText::GetEmpty(), Message));
		TestTrue(TEXT("UI accepts an ordinary name"), Handle->VerifyNameTextChanged(FText::FromString(TEXT("Dots")), Message));
		TestFalse(TEXT("UI refuses text too long for a name without making one"), Handle->VerifyNameTextChanged(FText::FromString(FString::ChrN(NAME_SIZE, TEXT('a'))), Message));
		TestFalse(TEXT("Over-long text gives a reason"), Message.IsEmpty());

		System->GetEmitterHandles()[0].SetName(TEXT("System"), *System);
		TestTrue(TEXT("UI accepts committing a legacy reserved name unchanged"), Handle->VerifyNameTextChanged(FText::FromString(TEXT("System")), Message));
		TestTrue(TEXT("UI still allows renaming away from it"), Handle->VerifyNameTextChanged(FText::FromString(TEXT("Dots")), Message));
	});

	It("Native sanitization still notifies when the setter is invoked", [this]()
	{
		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = CreateView(*System);
		TestTrue(TEXT("Set a name with the native replacement character"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("With_Space")));
		TSharedRef<FNotifications> Notifications = Observe(Handle);
		TestTrue(TEXT("Sanitized no-op still invokes the setter"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("With Space")));
		CheckNotifications(*Notifications, TEXT("With_Space"));
	});

	It("Reset and reinitialize do not duplicate listeners", [this]()
	{
		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = CreateView(*System);
		TSharedRef<FNotifications> Notifications = Observe(Handle);
		Handle->Reset();
		TestTrue(TEXT("Rename while view is reset"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("WhileReset")));
		TestTrue(TEXT("Reset view receives no notification"), Notifications->Order.IsEmpty());
		Handle->Initialize(Models[0], 0, {});
		Handle->Initialize(Models[0], 0, {});
		TestTrue(TEXT("Rename after reinitialization"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("AfterReset")));
		CheckNotifications(*Notifications, TEXT("AfterReset"));
	});

	It("Cleaned up views receive no later rename notifications", [this]()
	{
		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = CreateView(*System);
		TSharedRef<FNotifications> Notifications = Observe(Handle);
		Models[0]->Cleanup();
		Models.Empty();
		TestTrue(TEXT("Rename after view cleanup"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("AfterCleanup")));
		TestTrue(TEXT("Retained finalized handle receives no notification"), Notifications->Order.IsEmpty());
	});
}

BEGIN_DEFINE_SPEC(FNiagaraCopyEmitterHandlesSpec, "Niagara.Editor.AssetOperations.CopyEmitterHandles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
	TStrongObjectPtr<UNiagaraSystem> Source;
	TStrongObjectPtr<UNiagaraSystem> Target;
	TArray<TSharedRef<FNiagaraSystemViewModel>> Models;
	FGuid SourceEmitterId;
	UNiagaraScript* ScratchPad = nullptr;
	FNiagaraVariable Shared;
	FNiagaraVariable Conflict;
	FNiagaraVariable Missing;
	FNiagaraVariable Material;
	TArray<UNiagaraSystem*> ListChanges;
	FDelegateHandle ListChangedHandle;

	void CreateFloatParameter(UNiagaraSystem& System, const FNiagaraVariable& Parameter, float Value)
	{
		TestTrue(*FString::Printf(TEXT("Created %s"), *Parameter.GetName().ToString()), UE::Niagara::AssetOperations::CreateUserParameter(System, Parameter, FNiagaraVariant(&Value, sizeof(Value)), false));
	}

	const FNiagaraEmitterHandle* FindHandle(UNiagaraSystem& System, const FGuid& EmitterHandleId)
	{
		return System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == EmitterHandleId; });
	}

	UNiagaraGraph* GetGraph(const FNiagaraEmitterHandle& Handle)
	{
		UNiagaraScriptSource* ScriptSource = Cast<UNiagaraScriptSource>(Handle.GetEmitterData()->GraphSource);
		return ScriptSource ? ScriptSource->NodeGraph : nullptr;
	}

	/** The scratch pad scripts the handle's function calls call. */
	TArray<UNiagaraScript*> GetCalledScratchPads(const FNiagaraEmitterHandle& Handle)
	{
		TArray<UNiagaraScript*> Called;
		TArray<UNiagaraNodeFunctionCall*> FunctionCalls;
		GetGraph(Handle)->GetNodesOfClass<UNiagaraNodeFunctionCall>(FunctionCalls);
		for (UNiagaraNodeFunctionCall* FunctionCall : FunctionCalls)
		{
			if (FunctionCall->FunctionScript && !FunctionCall->FunctionScript->IsAsset())
			{
				Called.Add(FunctionCall->FunctionScript);
			}
		}
		return Called;
	}

	TArray<FNiagaraVariable> GetUserParameters(UNiagaraSystem& System)
	{
		TArray<FNiagaraVariable> Parameters;
		System.GetExposedParameters().GetUserParameters(Parameters);
		return Parameters;
	}

	UNiagaraGraph* GetGraph(UNiagaraScript& Script)
	{
		UNiagaraScriptSource* ScriptSource = Cast<UNiagaraScriptSource>(Script.GetLatestSource());
		return ScriptSource ? ScriptSource->NodeGraph : nullptr;
	}

	void AddReads(UNiagaraGraph& Graph, TConstArrayView<FNiagaraVariable> Parameters)
	{
		FGraphNodeCreator<UNiagaraNodeParameterMapGet> Creator(Graph);
		UNiagaraNodeParameterMapGet* Read = Creator.CreateNode();
		Creator.Finalize();
		for (const FNiagaraVariable& Parameter : Parameters)
		{
			FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(Read, false, Parameter);
		}
	}

	/** Whether a map get node of Graph reads Parameter. */
	bool Reads(UNiagaraGraph& Graph, const FNiagaraVariable& Parameter)
	{
		TArray<UNiagaraNodeParameterMapGet*> MapGets;
		Graph.GetNodesOfClass<UNiagaraNodeParameterMapGet>(MapGets);
		return MapGets.ContainsByPredicate([&Parameter](UNiagaraNodeParameterMapGet* MapGet)
		{
			TArray<UEdGraphPin*> OutputPins;
			MapGet->GetOutputPins(OutputPins);
			return OutputPins.ContainsByPredicate([&Parameter](UEdGraphPin* Pin) { return UEdGraphSchema_Niagara::PinToNiagaraVariable(Pin) == Parameter; });
		});
	}

	/** The texture data interface of a new input node in Graph, bound to Parameter. */
	UNiagaraDataInterfaceTexture* AddTextureBinding(UNiagaraGraph& Graph, const FNiagaraVariable& Parameter)
	{
		FGraphNodeCreator<UNiagaraNodeInput> Creator(Graph);
		UNiagaraNodeInput* Input = Creator.CreateNode();
		FNiagaraEditorUtilities::InitializeParameterInputNode(*Input, FNiagaraTypeDefinition(UNiagaraDataInterfaceTexture::StaticClass()), &Graph, TEXT("Module.Texture"));
		Creator.Finalize();
		UNiagaraDataInterfaceTexture* DataInterface = Cast<UNiagaraDataInterfaceTexture>(Input->GetDataInterface());
		if (TestNotNull(TEXT("The input node has a texture data interface"), DataInterface))
		{
			DataInterface->TextureUserParameter.Parameter = Parameter;
		}
		return DataInterface;
	}

	UNiagaraDataInterfaceTexture* FindTextureBinding(UNiagaraGraph& Graph)
	{
		TArray<UNiagaraNodeInput*> Inputs;
		Graph.GetNodesOfClass<UNiagaraNodeInput>(Inputs);
		for (UNiagaraNodeInput* Input : Inputs)
		{
			if (UNiagaraDataInterfaceTexture* DataInterface = Cast<UNiagaraDataInterfaceTexture>(Input->GetDataInterface()))
			{
				return DataInterface;
			}
		}
		return nullptr;
	}

	/** A scratch pad of Source that the fixture's scratch pad calls. */
	UNiagaraScript* AddInnerScratchPad()
	{
		UNiagaraScript* Inner = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
		Inner->Rename(nullptr, Source.Get(), REN_DontCreateRedirectors);
		Inner->ClearFlags(RF_Transient);
		Source->ScratchPadScripts.Add(Inner);
		FGraphNodeCreator<UNiagaraNodeFunctionCall> Creator(*GetGraph(*ScratchPad));
		UNiagaraNodeFunctionCall* Call = Creator.CreateNode();
		Call->FunctionScript = Inner;
		Creator.Finalize();
		return Inner;
	}

	TSharedRef<FNiagaraSystemViewModel> CreateView(UNiagaraSystem& System)
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		TSharedRef<FNiagaraSystemViewModel> Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(System, Options);
		Models.Add(Model);
		return Model;
	}

	/** Checks a copy from Source landed complete in Target, with Renamed the parameters the copy reported renaming. */
	void CheckCrossSystemCopy(const FGuid& CopiedId, const TMap<FNiagaraVariable, FNiagaraVariable>& Renamed)
	{
		const FNiagaraEmitterHandle* Copied = FindHandle(*Target, CopiedId);
		if (!TestNotNull(TEXT("The copy is in the target"), Copied))
		{
			return;
		}

		const TArray<UNiagaraScript*> Called = GetCalledScratchPads(*Copied);
		TestEqual(TEXT("The copy calls one scratch pad"), Called.Num(), 1);
		TestTrue(TEXT("It is the target's own copy of the source's"), Called.Num() == 1 && Called[0] != ScratchPad && Target->ScratchPadScripts.Contains(Called[0]));

		const FNiagaraVariable* RenamedConflict = Renamed.Find(Conflict);
		const FNiagaraVariable* RenamedMaterial = Renamed.Find(Material);
		if (!TestNotNull(TEXT("The float the target has as an int is renamed"), RenamedConflict) || !TestNotNull(TEXT("The material the target has as a float is renamed"), RenamedMaterial))
		{
			return;
		}
		TestEqual(TEXT("Only the two conflicts are renamed"), Renamed.Num(), 2);
		TestTrue(TEXT("Under new names of the source types"), RenamedConflict->GetName() != Conflict.GetName() && RenamedConflict->GetType() == Conflict.GetType() && RenamedMaterial->GetType() == Material.GetType());

		FNiagaraUserRedirectionParameterStore& Store = Target->GetExposedParameters();
		TestEqual(TEXT("The renamed float keeps the source value"), Store.GetParameterValue<float>(*RenamedConflict), 3.0f);
		TestEqual(TEXT("The missing float is added with its source value"), Store.GetParameterValue<float>(Missing), 5.0f);
		TestTrue(TEXT("The target's own int is left"), Store.FindParameterVariable(FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), Conflict.GetName())) != nullptr);
		TestTrue(TEXT("The renamed material keeps the source material"), Store.GetUObject(*RenamedMaterial) == UMaterial::GetDefaultMaterial(MD_Surface));
		TestEqual(TEXT("The shared float is not duplicated"), GetUserParameters(*Target).FilterByPredicate([](const FNiagaraVariable& Parameter) { return Parameter.GetName().ToString().Contains(TEXT("Shared")); }).Num(), 1);
		TestEqual(TEXT("The shared float keeps the target's value"), Store.GetParameterValue<float>(Shared), 2.0f);

		const TArray<FNiagaraVariable> Referenced = FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(*Copied);
		TestTrue(TEXT("The copy reads the renamed float"), Referenced.Contains(*RenamedConflict) && !Referenced.Contains(Conflict));
		TestTrue(TEXT("The copy's renderer binds the renamed material"), Referenced.Contains(*RenamedMaterial) && !Referenced.Contains(Material));
		TestTrue(TEXT("The copy still reads the shared and missing floats"), Referenced.Contains(Shared) && Referenced.Contains(Missing));
		TestTrue(TEXT("The source emitter is left reading its own parameters"), FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(*FindHandle(*Source, SourceEmitterId)).Contains(Conflict));
	}
END_DEFINE_SPEC(FNiagaraCopyEmitterHandlesSpec)

void FNiagaraCopyEmitterHandlesSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
		Source.Reset(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(SourceEmitterId));
		FGuid TargetEmitterId;
		Target.Reset(FNiagaraEditorTestUtilities::CreateTestSystemWithEmitter(TargetEmitterId));
		// Load fixups replace the emitters' graphs, so they run before the fixture edits them, and outside the tested transaction.
		Source->EnsureFullyLoaded();
		Target->EnsureFullyLoaded();

		ScratchPad = FNiagaraEditorTestUtilities::CreateTestModuleScript({});
		ScratchPad->Rename(nullptr, Source.Get(), REN_DontCreateRedirectors);
		ScratchPad->ClearFlags(RF_Transient);
		Source->ScratchPadScripts.Add(ScratchPad);
		if (UNiagaraNodeOutput* Output = FNiagaraEditorTestUtilities::FindTestOutputNode(*Source, SourceEmitterId, ENiagaraScriptUsage::ParticleUpdateScript))
		{
			FNiagaraEditorTestUtilities::AddTestModule(*Output, *ScratchPad);
		}

		Shared = FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Shared"));
		Conflict = FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Conflict"));
		Missing = FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Missing"));
		Material = FNiagaraVariable(FNiagaraTypeDefinition(UMaterialInterface::StaticClass()), TEXT("User.Material"));
		CreateFloatParameter(*Source, Shared, 1.0f);
		CreateFloatParameter(*Source, Conflict, 3.0f);
		CreateFloatParameter(*Source, Missing, 5.0f);
		TestTrue(TEXT("Created the material"), CreateUserParameter(*Source, Material, FNiagaraVariant(TObjectPtr<UObject>(UMaterial::GetDefaultMaterial(MD_Surface))), false));
		CreateFloatParameter(*Target, Shared, 2.0f);
		const int32 TargetConflictValue = 7;
		TestTrue(TEXT("Created the target's int"), CreateUserParameter(*Target, FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), Conflict.GetName()), FNiagaraVariant(&TargetConflictValue, sizeof(TargetConflictValue)), false));
		CreateFloatParameter(*Target, FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), Material.GetName()), 9.0f);

		// The source emitter reads the floats through its graph and binds the material through a renderer.
		const FNiagaraEmitterHandle& SourceHandle = *FindHandle(*Source, SourceEmitterId);
		FGraphNodeCreator<UNiagaraNodeParameterMapGet> Creator(*GetGraph(SourceHandle));
		UNiagaraNodeParameterMapGet* Read = Creator.CreateNode();
		Creator.Finalize();
		for (const FNiagaraVariable& Parameter : { Shared, Conflict, Missing })
		{
			FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(Read, false, Parameter);
		}
		const FVersionedNiagaraEmitter SourceInstance = SourceHandle.GetInstance();
		UNiagaraSpriteRendererProperties* Sprite = NewObject<UNiagaraSpriteRendererProperties>(SourceInstance.Emitter, NAME_None, RF_Transactional);
		Sprite->MaterialUserParamBinding.Parameter = Material;
		SourceInstance.Emitter->AddRenderer(Sprite, SourceInstance.Version);

		ListChangedHandle = OnPostEmitterListChange().AddLambda([this](UNiagaraSystem& System) { ListChanges.Add(&System); });
		Transactions->Reset();
	});

	AfterEach([this]()
	{
		OnPostEmitterListChange().Remove(ListChangedHandle);
		ListChanges.Empty();
		for (const TSharedRef<FNiagaraSystemViewModel>& Model : Models)
		{
			Model->Cleanup();
		}
		Models.Empty();
		Source->KillAllActiveCompilations();
		Target->KillAllActiveCompilations();
		FNiagaraScriptMergeManager::Get()->ClearMergeAdapterCache();
		Source.Reset();
		Target.Reset();
		Transactions.Reset();
		ScratchPad = nullptr;
	});

	It("From another system, the copy calls the target's scratch pads and brings its user parameters, in one transaction that undo and redo replay", [this]()
	{
		const int32 NumHandles = Target->GetEmitterHandles().Num();
		TMap<FNiagaraVariable, FNiagaraVariable> Renamed;
		const TArray<FGuid> CopiedIds = CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Target, &Renamed);
		if (!TestEqual(TEXT("One copy"), CopiedIds.Num(), 1) || !TestTrue(TEXT("It is valid"), CopiedIds[0].IsValid()))
		{
			return;
		}
		CheckCrossSystemCopy(CopiedIds[0], Renamed);
		TestTrue(TEXT("The emitter list changes once, for the target"), ListChanges.Num() == 1 && ListChanges[0] == Target.Get());
		if (TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1))
		{
			TestEqual(TEXT("Titled as a copy"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Copy emitter handle")));
		}

		const FNiagaraVariable RenamedConflict = Renamed.FindRef(Conflict);
		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestEqual(TEXT("Undo removes the copy"), Target->GetEmitterHandles().Num(), NumHandles);
		TestTrue(TEXT("Undo removes the parameters it added"), Target->GetExposedParameters().FindParameterVariable(Missing) == nullptr && Target->GetExposedParameters().FindParameterVariable(RenamedConflict) == nullptr);
		TestTrue(TEXT("Redo"), Transactions->Redo());
		TestEqual(TEXT("Redo restores the copy"), Target->GetEmitterHandles().Num(), NumHandles + 1);
		CheckCrossSystemCopy(CopiedIds[0], Renamed);
	});

	It("A renamed parameter avoids the names of the copy's other references, and a reference the source lacks stays unresolved", [this]()
	{
		const FNiagaraVariable Taken(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Conflict001"));
		const FNiagaraVariable Absent(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Absent"));
		CreateFloatParameter(*Source, Taken, 11.0f);
		const int32 TargetAbsentValue = 4;
		TestTrue(TEXT("Created the target's int"), CreateUserParameter(*Target, FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), Absent.GetName()), FNiagaraVariant(&TargetAbsentValue, sizeof(TargetAbsentValue)), false));
		FGraphNodeCreator<UNiagaraNodeParameterMapGet> Creator(*GetGraph(*FindHandle(*Source, SourceEmitterId)));
		UNiagaraNodeParameterMapGet* Read = Creator.CreateNode();
		Creator.Finalize();
		FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(Read, false, Taken);
		FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(Read, false, Absent);

		TMap<FNiagaraVariable, FNiagaraVariable> Renamed;
		const TArray<FGuid> CopiedIds = CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Target, &Renamed);
		const FNiagaraEmitterHandle* Copied = CopiedIds.Num() == 1 ? FindHandle(*Target, CopiedIds[0]) : nullptr;
		if (!TestNotNull(TEXT("The copy is in the target"), Copied) || !TestTrue(TEXT("The conflict is renamed"), Renamed.Contains(Conflict)))
		{
			return;
		}
		TestNotEqual(TEXT("Not to a name the copy also references"), Renamed[Conflict].GetName(), Taken.GetName());
		TestEqual(TEXT("The referenced name keeps its own source value"), Target->GetExposedParameters().GetParameterValue<float>(Taken), 11.0f);
		TestEqual(TEXT("And the renamed one its own"), Target->GetExposedParameters().GetParameterValue<float>(Renamed[Conflict]), 3.0f);
		TestFalse(TEXT("A reference the source lacks is not renamed"), Renamed.Contains(Absent));
		TestNull(TEXT("Nor added"), Target->GetExposedParameters().FindParameterVariable(Absent));
		TestTrue(TEXT("The copy still references it, unresolved"), FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(*Copied).Contains(Absent));
	});

	It("Copies in one batch share each renamed parameter", [this]()
	{
		TMap<FNiagaraVariable, FNiagaraVariable> Renamed;
		const TArray<FGuid> CopiedIds = CopyEmitterHandles({ { Source.Get(), SourceEmitterId }, { Source.Get(), SourceEmitterId } }, *Target, &Renamed);
		if (!TestEqual(TEXT("Two copies"), CopiedIds.Num(), 2))
		{
			return;
		}
		CheckCrossSystemCopy(CopiedIds[0], Renamed);
		CheckCrossSystemCopy(CopiedIds[1], Renamed);
		TestEqual(TEXT("One parameter is added per conflict"), GetUserParameters(*Target).FilterByPredicate([](const FNiagaraVariable& Parameter) { return Parameter.GetName().ToString().Contains(TEXT("Conflict")); }).Num(), 2);
		TestEqual(TEXT("The emitter list changes once"), ListChanges.Num(), 1);
		TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1);
	});

	It("Brings the user parameters only its scratch pads read, and points the target's scratch pads at a renamed one", [this]()
	{
		const FNiagaraVariable ScratchOnly(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.ScratchOnly"));
		const FNiagaraVariable InnerOnly(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.InnerOnly"));
		const FNiagaraVariable ScratchConflict(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.ScratchConflict"));
		CreateFloatParameter(*Source, ScratchOnly, 13.0f);
		CreateFloatParameter(*Source, InnerOnly, 19.0f);
		CreateFloatParameter(*Source, ScratchConflict, 17.0f);
		const FNiagaraVariable ScratchTexture(FNiagaraTypeDefinition(UTexture::StaticClass()), TEXT("User.ScratchTexture"));
		TestTrue(TEXT("Created the texture"), CreateUserParameter(*Source, ScratchTexture, FNiagaraVariant(TObjectPtr<UObject>(GEngine->DefaultTexture)), false));
		CreateFloatParameter(*Target, FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), ScratchTexture.GetName()), 29.0f);
		const int32 TargetConflictValue = 23;
		TestTrue(TEXT("Created the target's int"), CreateUserParameter(*Target, FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), ScratchConflict.GetName()), FNiagaraVariant(&TargetConflictValue, sizeof(TargetConflictValue)), false));
		UNiagaraScript* Inner = AddInnerScratchPad();
		AddReads(*GetGraph(*ScratchPad), { ScratchOnly, ScratchConflict });
		AddReads(*GetGraph(*Inner), { InnerOnly, ScratchConflict });
		UNiagaraDataInterfaceTexture* SourceTexture = AddTextureBinding(*GetGraph(*Inner), ScratchTexture);

		TMap<FNiagaraVariable, FNiagaraVariable> Renamed;
		const TArray<FGuid> CopiedIds = CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Target, &Renamed);
		const FNiagaraEmitterHandle* Copied = CopiedIds.Num() == 1 ? FindHandle(*Target, CopiedIds[0]) : nullptr;
		const TArray<UNiagaraScript*> Called = Copied ? GetCalledScratchPads(*Copied) : TArray<UNiagaraScript*>();
		if (!TestNotNull(TEXT("The copy is in the target"), Copied) || !TestEqual(TEXT("It calls one scratch pad"), Called.Num(), 1) || !TestTrue(TEXT("The scratch pad conflict is renamed"), Renamed.Contains(ScratchConflict)))
		{
			return;
		}
		FNiagaraUserRedirectionParameterStore& Store = Target->GetExposedParameters();
		TestEqual(TEXT("A parameter only the scratch pad reads comes with its source value"), Store.GetParameterValue<float>(ScratchOnly), 13.0f);
		TestEqual(TEXT("And one only the scratch pad it calls reads"), Store.GetParameterValue<float>(InnerOnly), 19.0f);
		TestEqual(TEXT("The renamed one keeps its source value"), Store.GetParameterValue<float>(Renamed[ScratchConflict]), 17.0f);

		UNiagaraGraph* CopiedGraph = GetGraph(*Called[0]);
		TestTrue(TEXT("The target's scratch pad reads the renamed parameter"), CopiedGraph && Reads(*CopiedGraph, Renamed[ScratchConflict]) && !Reads(*CopiedGraph, ScratchConflict));
		TArray<UNiagaraNodeFunctionCall*> InnerCalls;
		if (CopiedGraph)
		{
			CopiedGraph->GetNodesOfClass<UNiagaraNodeFunctionCall>(InnerCalls);
		}
		UNiagaraScript* CopiedInner = InnerCalls.Num() == 1 ? InnerCalls[0]->FunctionScript.Get() : nullptr;
		TestNotNull(TEXT("The target's scratch pad calls one scratch pad"), CopiedInner);
		if (CopiedInner)
		{
			TestTrue(TEXT("The target's own copy of the source's"), CopiedInner != Inner && Target->ScratchPadScripts.Contains(CopiedInner));
			UNiagaraGraph* CopiedInnerGraph = GetGraph(*CopiedInner);
			TestTrue(TEXT("Which reads the renamed parameter"), CopiedInnerGraph && Reads(*CopiedInnerGraph, Renamed[ScratchConflict]) && !Reads(*CopiedInnerGraph, ScratchConflict));
		}
		TestTrue(TEXT("The source's scratch pads still read the source's parameter"), Reads(*GetGraph(*ScratchPad), ScratchConflict) && Reads(*GetGraph(*Inner), ScratchConflict));

		const FNiagaraVariable* RenamedTexture = Renamed.Find(ScratchTexture);
		if (TestNotNull(TEXT("The texture a scratch pad's data interface binds is renamed"), RenamedTexture))
		{
			TestTrue(TEXT("Keeping its source value"), Store.GetUObject(*RenamedTexture) == GEngine->DefaultTexture);
			UNiagaraDataInterfaceTexture* CopiedTexture = CopiedInner ? FindTextureBinding(*GetGraph(*CopiedInner)) : nullptr;
			TestTrue(TEXT("The target's data interface binds the renamed texture"), CopiedTexture && CopiedTexture != SourceTexture && CopiedTexture->TextureUserParameter.Parameter == *RenamedTexture);
		}
		TestTrue(TEXT("The source's data interface still binds the source's texture"), SourceTexture && SourceTexture->TextureUserParameter.Parameter == ScratchTexture);
	});

	It("Renaming one emitter's references leaves a scratch pad another emitter also calls", [this]()
	{
		const FNiagaraVariable ScratchRead(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.ScratchRead"));
		const FNiagaraVariable Renamed(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.ScratchRenamed"));
		CreateFloatParameter(*Source, ScratchRead, 31.0f);
		AddReads(*GetGraph(*ScratchPad), { ScratchRead });
		const TArray<FGuid> CopiedIds = CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Source);
		if (!TestEqual(TEXT("One copy, calling the same scratch pad"), CopiedIds.Num(), 1))
		{
			return;
		}
		FNiagaraEditorUtilities::UserParameters::ReplaceUserParameterReferences(*FindHandle(*Source, SourceEmitterId), ScratchRead, Renamed, false);
		TestTrue(TEXT("The shared scratch pad still reads the parameter"), Reads(*GetGraph(*ScratchPad), ScratchRead) && !Reads(*GetGraph(*ScratchPad), Renamed));
	});

	It("Within one system, the copy shares the system's scratch pads and parameters", [this]()
	{
		const int32 NumScratchPads = Source->ScratchPadScripts.Num();
		const int32 NumParameters = GetUserParameters(*Source).Num();
		TMap<FNiagaraVariable, FNiagaraVariable> Renamed;
		const TArray<FGuid> CopiedIds = CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Source, &Renamed);
		const FNiagaraEmitterHandle* Copied = CopiedIds.Num() == 1 ? FindHandle(*Source, CopiedIds[0]) : nullptr;
		if (!TestNotNull(TEXT("The copy is in the system"), Copied))
		{
			return;
		}
		TestTrue(TEXT("It calls the system's scratch pad"), GetCalledScratchPads(*Copied) == TArray<UNiagaraScript*>({ ScratchPad }));
		TestEqual(TEXT("No scratch pad is added"), Source->ScratchPadScripts.Num(), NumScratchPads);
		TestEqual(TEXT("No parameter is added"), GetUserParameters(*Source).Num(), NumParameters);
		TestTrue(TEXT("None is renamed"), Renamed.IsEmpty());
		TestTrue(TEXT("The copy reads the system's parameters"), FNiagaraEditorUtilities::UserParameters::GetReferencedUserParametersFromEmitter(*Copied).Contains(Conflict));
	});

	It("Rejects a missing source or a target without system scripts with no edit, transaction or notification", [this]()
	{
		const int32 NumHandles = Target->GetEmitterHandles().Num();
		const int32 NumParameters = GetUserParameters(*Target).Num();
		TestTrue(TEXT("An unknown handle is refused"), CopyEmitterHandles({ { Source.Get(), SourceEmitterId }, { Source.Get(), FGuid::NewGuid() } }, *Target).IsEmpty());
		TestTrue(TEXT("A null system is refused"), CopyEmitterHandles({ { nullptr, SourceEmitterId } }, *Target).IsEmpty());
		TestTrue(TEXT("An empty batch is refused"), CopyEmitterHandles({}, *Target).IsEmpty());
		TStrongObjectPtr<UNiagaraSystem> Bare(NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient));
		TestTrue(TEXT("A bare target is refused"), CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Bare).IsEmpty());
		TestEqual(TEXT("No handle is added"), Target->GetEmitterHandles().Num(), NumHandles);
		TestEqual(TEXT("No parameter is added"), GetUserParameters(*Target).Num(), NumParameters);
		TestEqual(TEXT("No transaction"), Transactions->GetQueueLength(), 0);
		TestTrue(TEXT("No notification"), ListChanges.IsEmpty());
	});

	It("Without its own transaction, it records into the caller's", [this]()
	{
		{
			const FScopedTransaction Outer(NSLOCTEXT("NiagaraCopyEmitterHandlesSpec", "Outer", "Outer"));
			TestEqual(TEXT("One copy"), CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Target, nullptr, false).Num(), 1);
		}
		if (TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1))
		{
			TestEqual(TEXT("The caller's"), Transactions->GetUndoTitle(0).ToString(), FString(TEXT("Outer")));
		}
		TestTrue(TEXT("Undo"), Transactions->Undo());
		TestTrue(TEXT("Undo removes the added parameter"), Target->GetExposedParameters().FindParameterVariable(Missing) == nullptr);
	});

	It("An open view of the target rebuilds its emitters and one of another system does not", [this]()
	{
		TSharedRef<FNiagaraSystemViewModel> TargetModel = CreateView(*Target);
		TSharedRef<FNiagaraSystemViewModel> SourceModel = CreateView(*Source);
		const int32 NumTargetViews = TargetModel->GetEmitterHandleViewModels().Num();
		const int32 NumSourceViews = SourceModel->GetEmitterHandleViewModels().Num();
		TestEqual(TEXT("One copy"), CopyEmitterHandles({ { Source.Get(), SourceEmitterId } }, *Target).Num(), 1);
		TestEqual(TEXT("The target's view gains the copy"), TargetModel->GetEmitterHandleViewModels().Num(), NumTargetViews + 1);
		TestEqual(TEXT("The source's view is unchanged"), SourceModel->GetEmitterHandleViewModels().Num(), NumSourceViews);
	});

	It("The editor's duplicate makes the same complete copy", [this]()
	{
		TSharedRef<FNiagaraSystemViewModel> TargetModel = CreateView(*Target);
		const int32 NumHandles = Target->GetEmitterHandles().Num();
		TargetModel->DuplicateEmitters({ { Source->GetPathName(), SourceEmitterId, nullptr } });
		if (!TestEqual(TEXT("The duplicate is added"), Target->GetEmitterHandles().Num(), NumHandles + 1))
		{
			return;
		}
		const FGuid CopiedId = Target->GetEmitterHandles().Last().GetId();
		TMap<FNiagaraVariable, FNiagaraVariable> Renamed;
		for (const FNiagaraVariable& Parameter : GetUserParameters(*Target))
		{
			FNiagaraVariable Redirected = Parameter;
			Target->GetExposedParameters().RedirectUserVariable(Redirected);
			if (Redirected.GetName() != Conflict.GetName() && Redirected.GetName().ToString().Contains(TEXT("Conflict")))
			{
				Renamed.Add(Conflict, FNiagaraVariable(Conflict.GetType(), Redirected.GetName()));
			}
			else if (Redirected.GetName() != Material.GetName() && Redirected.GetName().ToString().Contains(TEXT("Material")))
			{
				Renamed.Add(Material, FNiagaraVariable(Material.GetType(), Redirected.GetName()));
			}
		}
		CheckCrossSystemCopy(CopiedId, Renamed);
		TestEqual(TEXT("One transaction"), Transactions->GetQueueLength(), 1);
	});
}

#endif
