// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraRendererAssetOperations.h"
#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "HAL/FileManager.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/Stack/NiagaraStackEntry.h"
#include "ViewModels/Stack/NiagaraStackRendererItem.h"
#include "ViewModels/Stack/NiagaraStackRenderersOwner.h"
#include "ViewModels/Stack/NiagaraStackRenderItemGroup.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"

BEGIN_DEFINE_SPEC(FNiagaraRendererAssetOperationsSpec, "System.Plugins.Niagara.Editor.AssetOperations.RendererReorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Standard;
	TStrongObjectPtr<UNiagaraStatelessEmitter> Stateless;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	TSharedPtr<FNiagaraSystemViewModel> Model;
	FVersionedNiagaraEmitter Versioned;
	TArray<UNiagaraRendererProperties*> OriginalOrder;
	FDelegateHandle StandardObserver;
	FDelegateHandle StatelessObserver;
	int32 Notifications = 0;
	bool bUseStateless = false;

	FNiagaraEmitterHandle& Handle() const
	{
		return System->GetEmitterHandle(bUseStateless ? 1 : 0);
	}
	UObject* Owner() const
	{
		return bUseStateless ? static_cast<UObject*>(Stateless.Get()) : Standard.Get();
	}
	const TArray<UNiagaraRendererProperties*>& Renderers() const
	{
		return bUseStateless ? Stateless->GetRenderers() : Versioned.GetEmitterData()->GetRenderers();
	}
	bool Move(UNiagaraRendererProperties* Renderer, int32 Index, bool bShouldTransact = true)
	{
		return UE::Niagara::AssetOperations::MoveRenderer(Handle(), Renderer, Index, bShouldTransact);
	}
	bool CanMove(UNiagaraRendererProperties* Renderer, int32 Index)
	{
		return UE::Niagara::AssetOperations::CanMoveRenderer(Handle(), Renderer, Index);
	}
	void AddRenderer()
	{
		UNiagaraRendererProperties* Renderer = NewObject<UNiagaraSpriteRendererProperties>(Owner(), NAME_None, RF_Transactional);
		if (bUseStateless)
		{
			Stateless->AddRenderer(Renderer, FGuid());
		}
		else
		{
			Standard->AddRenderer(Renderer, Versioned.Version);
		}
	}
	void Observe()
	{
		Notifications = 0;
		if (bUseStateless)
		{
			StatelessObserver = Stateless->OnRenderersChanged().AddLambda([this]() { ++Notifications; });
		}
		else
		{
			StandardObserver = Standard->OnRenderersChanged().AddLambda([this]() { ++Notifications; });
		}
	}
	void CreateView(bool bProcessingOnly = false, bool bInherit = false);
	UNiagaraStackRenderItemGroup* RendererGroup();
	TArray<UNiagaraStackRendererItem*> RendererItems();
END_DEFINE_SPEC(FNiagaraRendererAssetOperationsSpec)

void FNiagaraRendererAssetOperationsSpec::CreateView(bool bProcessingOnly, bool bInherit)
{
	using namespace UE::Niagara::AssetOperations;
	Standard->OnRenderersChanged().Remove(StandardObserver);
	Stateless->OnRenderersChanged().Remove(StatelessObserver);
	if (bInherit)
	{
		Standard->bIsInheritable = true;
		System->KillAllActiveCompilations();
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Standard.Get()));
		Standard.Reset(System->GetEmitterHandle(0).GetInstance().Emitter);
		Versioned = System->GetEmitterHandle(0).GetInstance();
	}
	FNiagaraSystemViewModelOptions Options;
	Options.bCanAutoCompile = false;
	Options.bCanSimulate = false;
	Options.bCompileForEdit = false;
	Options.bIsForDataProcessingOnly = bProcessingOnly;
	Model = MakeShared<FNiagaraSystemViewModel>();
	Model->Initialize(*System, Options);
	OriginalOrder = Renderers();
	Transactions->Reset(NSLOCTEXT("RendererReorderTests", "Ready", "Renderer fixture ready"));
	Observe();
}

UNiagaraStackRenderItemGroup* FNiagaraRendererAssetOperationsSpec::RendererGroup()
{
	const int32 HandleIndex = bUseStateless ? 1 : 0;
	UNiagaraStackEntry* Root = Model->GetEmitterHandleViewModels()[HandleIndex]->GetEmitterStackViewModel()->GetRootEntry();
	TArray<UNiagaraStackRenderItemGroup*> Groups;
	Root->GetUnfilteredChildrenOfType(Groups, true);
	return Groups.Num() == 1 ? Groups[0] : nullptr;
}

TArray<UNiagaraStackRendererItem*> FNiagaraRendererAssetOperationsSpec::RendererItems()
{
	TArray<UNiagaraStackRendererItem*> Items;
	if (UNiagaraStackRenderItemGroup* Group = RendererGroup())
	{
		Group->GetUnfilteredChildrenOfType(Items, false);
	}
	return Items;
}

void FNiagaraRendererAssetOperationsSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
		Standard.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		Standard->bIsInheritable = false;
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Standard.Get()));
		Standard.Reset(System->GetEmitterHandle(0).GetInstance().Emitter);
		Versioned = System->GetEmitterHandle(0).GetInstance();
		AddStatelessEmitter(*System, TEXT("ReorderTest"), false);
		Stateless.Reset(System->GetEmitterHandle(1).GetStatelessEmitter());
		const TArray<UNiagaraRendererProperties*> DefaultRenderers = Stateless->GetRenderers();
		for (UNiagaraRendererProperties* Renderer : DefaultRenderers)
		{
			Stateless->RemoveRenderer(Renderer, FGuid());
		}
		Transactions->Reset(NSLOCTEXT("RendererReorderTests", "SystemReady", "Renderer system ready"));
	});

	AfterEach([this]()
	{
		Standard->OnRenderersChanged().Remove(StandardObserver);
		Stateless->OnRenderersChanged().Remove(StatelessObserver);
		StandardObserver.Reset();
		StatelessObserver.Reset();
		if (Model)
		{
			Model->GetSystem().KillAllActiveCompilations();
			Model->Cleanup();
			Model.Reset();
		}
		if (System)
		{
			System->KillAllActiveCompilations();
		}
		System.Reset();
		Standard.Reset();
		Stateless.Reset();
		OriginalOrder.Empty();
		Versioned = FVersionedNiagaraEmitter();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	for (bool bStateless : {false, true})
	{
		Describe(bStateless ? TEXT("Stateless") : TEXT("Standard"), [this, bStateless]()
		{
			BeforeEach([this, bStateless]()
			{
				bUseStateless = bStateless;
				for (int32 Index = 0; Index < 3; ++Index)
				{
					AddRenderer();
				}
				OriginalOrder = Renderers();
				Observe();
			});

			It("Native final-index moves without views preserve identity and undo", [this]()
			{
				const FGuid HandleId = Handle().GetId();
				System->GetEmitterHandles().Reserve(System->GetEmitterHandles().Max() + 1);
				TestEqual(TEXT("System handle survives array relocation"), Handle().GetId(), HandleId);
				TestFalse(TEXT("Native fixture has no view model"), Model.IsValid());
				TestTrue(TEXT("Move middle to end"), Move(OriginalOrder[1], 2));
				TestEqual(TEXT("Final index is not an insertion offset"), Renderers(),
					TArray<UNiagaraRendererProperties*>({OriginalOrder[0], OriginalOrder[2], OriginalOrder[1]}));
				TestEqual(TEXT("One move event"), Notifications, 1);
				TestEqual(TEXT("One undo entry"), Transactions->GetQueueLength(), 1);
				TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction());
				TestEqual(TEXT("Undo restores exact order"), Renderers(), OriginalOrder);
				TestTrue(TEXT("Redo succeeds"), GEditor->RedoTransaction());
				TestEqual(TEXT("Redo restores final position"), Renderers()[2], OriginalOrder[1]);
				TestTrue(TEXT("Move back to first"), Move(OriginalOrder[1], 0));
				TestEqual(TEXT("Backward move retains remaining order"), Renderers(),
					TArray<UNiagaraRendererProperties*>({OriginalOrder[1], OriginalOrder[0], OriginalOrder[2]}));
			});

			It("Queries and rejected moves have no edit effects", [this]()
			{
				UNiagaraRendererProperties* NonMember = NewObject<UNiagaraSpriteRendererProperties>(Owner());
				UNiagaraRendererProperties* WrongOwner = NewObject<UNiagaraSpriteRendererProperties>();
				const FGuid ChangeId = Standard->GetChangeId();
				const bool bDirty = Owner()->GetOutermost()->IsDirty();
				TestTrue(TEXT("Valid query"), CanMove(OriginalOrder[1], 0));
				Handle().ClearEmitter();
				Handle().SetStatelessEmitter(nullptr);
				TestFalse(TEXT("Missing owner query rejected"), CanMoveRenderer(Handle(), OriginalOrder[1], 0));
				TestFalse(TEXT("Missing owner move rejected"), MoveRenderer(Handle(), OriginalOrder[1], 0));
				if (bUseStateless)
				{
					Handle().SetStatelessEmitter(Stateless.Get());
				}
				else
				{
					Handle().SetInstance(Versioned);
				}
				for (int32 Index : TArray<int32>({INDEX_NONE, 3, 1}))
				{
					TestFalse(FString::Printf(TEXT("Index %d ineligible"), Index), CanMove(OriginalOrder[1], Index));
					TestFalse(FString::Printf(TEXT("Index %d unchanged"), Index), Move(OriginalOrder[1], Index));
				}
				for (UNiagaraRendererProperties* Invalid : TArray<UNiagaraRendererProperties*>({nullptr, NonMember, WrongOwner}))
				{
					TestFalse(TEXT("Nonmember query rejected"), CanMove(Invalid, 0));
					TestFalse(TEXT("Nonmember move rejected"), Move(Invalid, 0));
				}
				TestEqual(TEXT("Order unchanged"), Renderers(), OriginalOrder);
				TestEqual(TEXT("No notification"), Notifications, 0);
				TestEqual(TEXT("No undo entry"), Transactions->GetQueueLength(), 0);
				TestEqual(TEXT("Change ID unchanged"), Standard->GetChangeId(), ChangeId);
				TestEqual(TEXT("Dirty state unchanged"), Owner()->GetOutermost()->IsDirty(), bDirty);
			});

			It("Suppressed transactions retain effects and compose into one undo", [this]()
			{
				{
					FScopedTransaction Outer(NSLOCTEXT("RendererReorderTests", "Batch", "Reorder renderers together"));
					TestTrue(TEXT("First composed move"), Move(OriginalOrder[0], 2, false));
					TestTrue(TEXT("Second composed move"), Move(OriginalOrder[1], 1, false));
				}
				TestEqual(TEXT("Each move notifies"), Notifications, 2);
				TestEqual(TEXT("One composed undo"), Transactions->GetQueueLength(), 1);
				TestTrue(TEXT("Undo composed moves"), GEditor->UndoTransaction());
				TestEqual(TEXT("Modify retained for both moves"), Renderers(), OriginalOrder);
				Transactions->Reset(NSLOCTEXT("RendererReorderTests", "Reset", "Reset renderer undo"));
				Notifications = 0;
				TestTrue(TEXT("No outer transaction required"), Move(OriginalOrder[0], 2, false));
				TestEqual(TEXT("Suppression creates no undo entry"), Transactions->GetQueueLength(), 0);
				TestEqual(TEXT("Suppression still notifies"), Notifications, 1);
			});

			It("Stack owners resolve reinitialized handle view models and reject reset or expired views", [this]()
			{
				CreateView(true);
				const int32 HandleIndex = bUseStateless ? 1 : 0;
				TSharedPtr<FNiagaraEmitterHandleViewModel> HandleViewModel = MakeShared<FNiagaraEmitterHandleViewModel>(true);
				HandleViewModel->Initialize(Model.ToSharedRef(), HandleIndex, nullptr);
				TSharedRef<INiagaraStackRenderersOwner> StackOwner = bUseStateless
					? FNiagaraStackRenderersOwnerStateless::CreateShared(HandleViewModel.ToSharedRef())
					: FNiagaraStackRenderersOwnerStandard::CreateShared(HandleViewModel.ToSharedRef());
				UNiagaraRendererProperties* Original = OriginalOrder[0];
				HandleViewModel->Reset();
				TestFalse(TEXT("Reset handle view is invalid"), StackOwner->IsValid());
				TestFalse(TEXT("Reset view cannot move old renderer"), StackOwner->CanMoveRenderer(Original, 1));
				StackOwner->MoveRenderer(Original, 1);
				TestEqual(TEXT("Reset view leaves original order unchanged"), Renderers(), OriginalOrder);
				TestEqual(TEXT("Rejected operations have no undo"), Transactions->GetQueueLength(), 0);

				TStrongObjectPtr<UNiagaraSystem> OtherSystem(DuplicateObject<UNiagaraSystem>(System.Get(), GetTransientPackage()));
				FNiagaraSystemViewModelOptions Options;
				Options.bCanAutoCompile = false;
				Options.bCanSimulate = false;
				Options.bCompileForEdit = false;
				Options.bIsForDataProcessingOnly = true;
				TSharedRef<FNiagaraSystemViewModel> OtherModel = MakeShared<FNiagaraSystemViewModel>();
				OtherModel->Initialize(*OtherSystem, Options);
				HandleViewModel->Initialize(OtherModel, HandleIndex, nullptr);
				TArray<UNiagaraRendererProperties*> CurrentRenderers;
				StackOwner->GetRenderers(CurrentRenderers);
				TestTrue(TEXT("Reinitialized owner is valid"), StackOwner->IsValid());
				TestFalse(TEXT("Old renderer rejected after reinitialization"), StackOwner->CanMoveRenderer(Original, 1));
				if (TestEqual(TEXT("Owner resolves replacement system collection"), CurrentRenderers.Num(), 3))
				{
					UNiagaraRendererProperties* Target = CurrentRenderers[0];
					StackOwner->MoveRenderer(Target, 1);
					CurrentRenderers.Reset();
					StackOwner->GetRenderers(CurrentRenderers);
					TestEqual(TEXT("Reorder targets replacement system"), CurrentRenderers[1], Target);
				}
				TestEqual(TEXT("Original system order unchanged"), Renderers(), OriginalOrder);
				HandleViewModel->Reset();
				HandleViewModel.Reset();
				TestFalse(TEXT("Expired view invalidates owner"), StackOwner->IsValid());
				TestFalse(TEXT("Expired view rejects reorder"), StackOwner->CanMoveRenderer(Original, 1));
				OtherModel->Cleanup();
				OtherSystem->KillAllActiveCompilations();
			});

			It("Stack commands and direct edits share view refresh and drag positioning", [this]()
			{
				CreateView();
				TArray<UNiagaraStackRendererItem*> Items = RendererItems();
				if (!TestEqual(TEXT("Three renderer entries"), Items.Num(), 3))
				{
					return;
				}
				TestFalse(TEXT("First cannot move up"), Items[0]->CanMoveRendererUp());
				TestFalse(TEXT("Last cannot move down"), Items[2]->CanMoveRendererDown());
				Items[1]->MoveRendererDown();
				TestEqual(TEXT("UI move has one native event"), Notifications, 1);
				TestEqual(TEXT("UI keeps its undo label"), Transactions->GetUndoContext().Title.ToString(), FString(TEXT("Move renderer down")));
				TestEqual(TEXT("Stack follows UI move"), RendererItems()[2]->GetRendererProperties(), OriginalOrder[1]);
				TestTrue(TEXT("Direct edit with a view"), Move(OriginalOrder[1], 0));
				Items = RendererItems();
				TestEqual(TEXT("Stack follows direct move"), Items[0]->GetRendererProperties(), OriginalOrder[1]);
				TestEqual(TEXT("Direct call has no duplicate event"), Notifications, 2);
				const TSharedRef<FNiagaraStackEntryDragDropOp> Drag = MakeShared<FNiagaraStackEntryDragDropOp>(
					TArray<UNiagaraStackEntry*>({Items[0]}));
				const UNiagaraStackEntry::FDropRequest Request(Drag, EItemDropZone::BelowItem,
					UNiagaraStackEntry::EDragOptions::None, UNiagaraStackEntry::EDropOptions::None);
				const TOptional<UNiagaraStackEntry::FDropRequestResponse> Result = Items[2]->Drop(Request);
				TestTrue(TEXT("Drag to end accepted"), Result.IsSet() && Result->DropZone.IsSet());
				TestEqual(TEXT("Drag converts insertion offset to final index"), Renderers()[2], OriginalOrder[1]);
				TestEqual(TEXT("Drag emits once"), Notifications, 3);
				Model->Cleanup();
				Model.Reset();
				TestTrue(TEXT("Native edit after view cleanup"), Move(OriginalOrder[1], 0));
				TestEqual(TEXT("Closed view does not interfere"), Renderers()[0], OriginalOrder[1]);
			});

			It("Unrelated views do not refresh and removed entries cannot move", [this]()
			{
				CreateView();
				TStrongObjectPtr<UNiagaraEmitter> OtherEmitter(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
				TStrongObjectPtr<UNiagaraSystem> OtherSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(OtherEmitter.Get()));
				FNiagaraSystemViewModelOptions Options;
				Options.bCanAutoCompile = false;
				Options.bCanSimulate = false;
				Options.bCompileForEdit = false;
				TSharedRef<FNiagaraSystemViewModel> OtherModel = MakeShared<FNiagaraSystemViewModel>();
				OtherModel->Initialize(*OtherSystem, Options);
				UNiagaraStackEntry* OtherRoot = OtherModel->GetEmitterHandleViewModels()[0]->GetEmitterStackViewModel()->GetRootEntry();
				int32 OtherRefreshes = 0;
				const FDelegateHandle Observer = OtherRoot->OnStructureChanged().AddLambda([&OtherRefreshes](ENiagaraStructureChangedFlags) { ++OtherRefreshes; });
				ON_SCOPE_EXIT
				{
					OtherRoot->OnStructureChanged().Remove(Observer);
					OtherSystem->KillAllActiveCompilations();
					OtherModel->Cleanup();
				};
				TestTrue(TEXT("Move observed asset"), Move(OriginalOrder[0], 2));
				TestEqual(TEXT("Unrelated stack has no structural notification"), OtherRefreshes, 0);
				TStrongObjectPtr<UNiagaraStackRendererItem> RemovedItem(RendererItems()[0]);
				UNiagaraRendererProperties* RemovedRenderer = RemovedItem->GetRendererProperties();
				if (bUseStateless)
				{
					Stateless->RemoveRenderer(RemovedRenderer, FGuid());
				}
				else
				{
					Standard->RemoveRenderer(RemovedRenderer, Versioned.Version);
				}
				TestFalse(TEXT("Removed entry cannot move up"), RemovedItem->CanMoveRendererUp());
				TestFalse(TEXT("Removed entry cannot move down"), RemovedItem->CanMoveRendererDown());
				const int32 EventsBefore = Notifications;
				const int32 UndoBefore = Transactions->GetQueueLength();
				RemovedItem->MoveRendererDown();
				TestEqual(TEXT("Stale command has no event"), Notifications, EventsBefore);
				TestEqual(TEXT("Stale command has no undo"), Transactions->GetQueueLength(), UndoBefore);
			});
		});
	}

	It("Handle mode selects the active renderer collection when both backing objects remain", [this]()
	{
		bUseStateless = false;
		AddRenderer();
		AddRenderer();
		UNiagaraRendererProperties* StandardRenderer = Renderers()[0];
		Handle().SetEmitterMode(*System, ENiagaraEmitterMode::Stateless);
		UNiagaraStatelessEmitter* ActiveStateless = Handle().GetStatelessEmitter();
		UNiagaraRendererProperties* StatelessRenderer = NewObject<UNiagaraSpriteRendererProperties>(ActiveStateless, NAME_None, RF_Transactional);
		ActiveStateless->AddRenderer(StatelessRenderer, FGuid());
		ActiveStateless->AddRenderer(NewObject<UNiagaraSpriteRendererProperties>(ActiveStateless, NAME_None, RF_Transactional), FGuid());
		TestTrue(TEXT("Standard backing retained in stateless mode"), Handle().GetInstance().Emitter == Standard.Get());
		TestFalse(TEXT("Inactive standard move rejected"), MoveRenderer(Handle(), StandardRenderer, 1));
		TestTrue(TEXT("Active stateless move accepted"), MoveRenderer(Handle(), StatelessRenderer, 1));
		TestFalse(TEXT("Stateless renderer has no base"), HasBaseRenderer(Handle(), StatelessRenderer));
		Handle().SetEmitterMode(*System, ENiagaraEmitterMode::Standard);
		TestEqual(TEXT("Stateless backing retained in standard mode"), Handle().GetStatelessEmitter(), ActiveStateless);
		TestFalse(TEXT("Inactive stateless move rejected"), MoveRenderer(Handle(), StatelessRenderer, 0));
		TestTrue(TEXT("Active standard move accepted"), MoveRenderer(Handle(), StandardRenderer, 1));
	});

	It("Standard version resolution rejects unknown versions and isolates selected data", [this]()
	{
		bUseStateless = false;
		AddRenderer();
		AddRenderer();
		Handle().SetInstanceVersion(FGuid::NewGuid());
		TestTrue(TEXT("Unversioned emitter resolves its sole data for an explicit GUID"),
			MoveRenderer(Handle(), Versioned.GetEmitterData()->GetRenderers()[0], 1));
		Handle().SetInstanceVersion(Versioned.Version);
		Standard->EnableVersioning();
		const FGuid OriginalVersion = Standard->GetExposedVersion().VersionGuid;
		const TArray<UNiagaraRendererProperties*> First = Standard->GetEmitterData(OriginalVersion)->GetRenderers();
		const FGuid OtherVersion = Standard->AddNewVersion(1, 1);
		const TArray<UNiagaraRendererProperties*> Other = Standard->GetEmitterData(OtherVersion)->GetRenderers();
		Observe();
		Handle().ClearEmitter();
		TestFalse(TEXT("Missing owner rejected"), MoveRenderer(Handle(), First[0], 1));
		Handle().SetInstance(Versioned);
		Handle().SetInstanceVersion(FGuid::NewGuid());
		TestFalse(TEXT("Unknown version rejected"), MoveRenderer(Handle(), First[0], 1));
		TestFalse(TEXT("Unknown version query rejected"), CanMoveRenderer(Handle(), First[0], 1));
		TestEqual(TEXT("Rejected versions do not notify"), Notifications, 0);
		Handle().SetInstanceVersion(OtherVersion);
		TestTrue(TEXT("Explicit version moved"), MoveRenderer(Handle(), Other[0], 1));
		TestEqual(TEXT("Other version unchanged"), Standard->GetEmitterData(OriginalVersion)->GetRenderers(), First);
		Handle().SetInstanceVersion(FGuid());
		TestTrue(TEXT("Empty GUID selects exposed version"), MoveRenderer(Handle(), First[0], 1));
		TestEqual(TEXT("Exposed version moved"), Standard->GetEmitterData(OriginalVersion)->GetRenderers()[1], First[0]);
	});

	It("Native renderer moves preserve inherited identity and undo", [this]()
	{
		bUseStateless = false;
		AddRenderer();
		AddRenderer();
		Standard->bIsInheritable = true;
		TStrongObjectPtr<UNiagaraSystem> ChildSystem(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Standard.Get()));
		ON_SCOPE_EXIT { ChildSystem->KillAllActiveCompilations(); };
		TStrongObjectPtr<UNiagaraEmitter> Child(ChildSystem->GetEmitterHandle(0).GetInstance().Emitter);
		const FVersionedNiagaraEmitter ChildVersion = ChildSystem->GetEmitterHandle(0).GetInstance();
		UNiagaraRendererProperties* Inherited = ChildVersion.GetEmitterData()->GetRenderers()[0];
		const TArray<UNiagaraRendererProperties*> InheritedOrder = ChildVersion.GetEmitterData()->GetRenderers();
		int32 ChildNotifications = 0;
		const FDelegateHandle ChildObserver = Child->OnRenderersChanged().AddLambda([&ChildNotifications]() { ++ChildNotifications; });
		ON_SCOPE_EXIT
		{
			Child->OnRenderersChanged().Remove(ChildObserver);
		};
		Transactions->Reset(NSLOCTEXT("RendererReorderTests", "InheritedReady", "Inherited fixture ready"));
		TestTrue(TEXT("Inherited merge identity recognized"), HasBaseRenderer(ChildSystem->GetEmitterHandle(0), Inherited));
		TestTrue(TEXT("Native query permits inherited moves"), CanMoveRenderer(ChildSystem->GetEmitterHandle(0), Inherited, 1));
		TestEqual(TEXT("Query has no notification"), ChildNotifications, 0);
		TestEqual(TEXT("Query has no undo entry"), Transactions->GetQueueLength(), 0);
		TestTrue(TEXT("Native move permits inherited moves"), MoveRenderer(ChildSystem->GetEmitterHandle(0), Inherited, 1));
		TestEqual(TEXT("Native move uses final index"), ChildVersion.GetEmitterData()->GetRenderers()[1], Inherited);
		TestTrue(TEXT("Moved renderer retains inherited identity"), HasBaseRenderer(ChildSystem->GetEmitterHandle(0), Inherited));
		TestEqual(TEXT("Native move notifies once"), ChildNotifications, 1);
		TestEqual(TEXT("Native move creates one undo entry"), Transactions->GetQueueLength(), 1);
		TestTrue(TEXT("Undo inherited native move"), GEditor->UndoTransaction());
		TestEqual(TEXT("Undo restores inherited order"), ChildVersion.GetEmitterData()->GetRenderers(), InheritedOrder);
		UNiagaraRendererProperties* Local = Inherited->StaticDuplicateWithNewMergeId(Child.Get());
		Child->AddRenderer(Local, ChildVersion.Version);
		TestFalse(TEXT("Copy has a local merge identity"), HasBaseRenderer(ChildSystem->GetEmitterHandle(0), Local));
		TestTrue(TEXT("Local renderer can cross an inherited position"), MoveRenderer(ChildSystem->GetEmitterHandle(0), Local, 0));
		TestEqual(TEXT("Local copy moved"), ChildVersion.GetEmitterData()->GetRenderers()[0], Local);
	});

	for (bool bProcessingOnly : {false, true})
	{
		It(bProcessingOnly ? TEXT("Processing stack preserves inherited reorder and copy") : TEXT("Normal stack rejects inherited reorder and permits copy"), [this, bProcessingOnly]()
		{
			bUseStateless = false;
			AddRenderer();
			AddRenderer();
			AddRenderer();
			CreateView(bProcessingOnly, true);
			TArray<UNiagaraStackRendererItem*> Items = RendererItems();
			if (!TestEqual(TEXT("Three inherited entries"), Items.Num(), 3))
			{
				return;
			}
			TestTrue(TEXT("Asset identity remains inherited"), HasBaseRenderer(Handle(), OriginalOrder[1]));
			TestEqual(TEXT("Up eligibility follows processing mode"), Items[1]->CanMoveRendererUp(), bProcessingOnly);
			TestEqual(TEXT("Down eligibility follows processing mode"), Items[1]->CanMoveRendererDown(), bProcessingOnly);
			Items[1]->MoveRendererUp();
			TestEqual(TEXT("Up applies only in processing mode"), Renderers()[bProcessingOnly ? 0 : 1], OriginalOrder[1]);
			Items = RendererItems();
			Items[bProcessingOnly ? 0 : 1]->MoveRendererDown();
			TestEqual(TEXT("Down restores order in processing mode"), Renderers(), OriginalOrder);
			TestEqual(TEXT("Commands have one event per actual move"), Notifications, bProcessingOnly ? 2 : 0);

			Items = RendererItems();
			const TSharedRef<FNiagaraStackEntryDragDropOp> Drag = MakeShared<FNiagaraStackEntryDragDropOp>(TArray<UNiagaraStackEntry*>({Items[2]}));
			const UNiagaraStackEntry::FDropRequest MoveRequest(Drag, EItemDropZone::AboveItem,
				UNiagaraStackEntry::EDragOptions::None, UNiagaraStackEntry::EDropOptions::None);
			const TOptional<UNiagaraStackEntry::FDropRequestResponse> MoveResult = Items[0]->Drop(MoveRequest);
			TestEqual(TEXT("Inherited drag follows processing mode"), MoveResult.IsSet() && MoveResult->DropZone.IsSet(), bProcessingOnly);
			TestEqual(TEXT("Backward drag uses final index"), Renderers()[bProcessingOnly ? 0 : 2], OriginalOrder[2]);

			Items = RendererItems();
			UNiagaraRendererProperties* CopySource = Items[2]->GetRendererProperties();
			const TSharedRef<FNiagaraStackEntryDragDropOp> CopyDrag = MakeShared<FNiagaraStackEntryDragDropOp>(TArray<UNiagaraStackEntry*>({Items[2]}));
			const UNiagaraStackEntry::FDropRequest CopyRequest(CopyDrag, EItemDropZone::AboveItem,
				UNiagaraStackEntry::EDragOptions::Copy, UNiagaraStackEntry::EDropOptions::None);
			const TOptional<UNiagaraStackEntry::FDropRequestResponse> CopyResult = Items[0]->Drop(CopyRequest);
			TestTrue(TEXT("Inherited copy accepted"), CopyResult.IsSet() && CopyResult->DropZone.IsSet());
			if (TestEqual(TEXT("Copy adds one renderer"), Renderers().Num(), 4))
			{
				TestTrue(TEXT("Copy is a distinct object at destination"), Renderers()[0] != CopySource);
				TestTrue(TEXT("Copy has a new merge identity"), Renderers()[0]->GetMergeId() != CopySource->GetMergeId());
				TestFalse(TEXT("Copy is locally owned"), HasBaseRenderer(Handle(), Renderers()[0]));
			}
		});
	}

	It("Renderer bindings finish rebuilding before a native move returns", [this]()
	{
		bUseStateless = false;
		AddRenderer();
		AddRenderer();
		FVersionedNiagaraEmitterData* Data = Versioned.GetEmitterData();
		// This uncompiled fixture has no static binding sources; a rebuild must discard stale bindings.
		const FNiagaraVariable StaleBinding(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Emitter.StaleRendererBinding"));
		Data->RendererBindings.AddParameter(StaleBinding);
		TestTrue(TEXT("Stale binding installed"), Data->RendererBindings.IndexOf(StaleBinding) != INDEX_NONE);
		TestTrue(TEXT("Move renderer"), MoveRenderer(Handle(), Data->GetRenderers()[0], 1));
		TestEqual(TEXT("Binding rebuild completed on return"), Data->RendererBindings.IndexOf(StaleBinding), INDEX_NONE);
	});

	It("Standard and stateless renderer order survives saving and reloading a system", [this]()
	{
		bUseStateless = false;
		AddRenderer();
		AddRenderer();
		AddRenderer();
		bUseStateless = true;
		AddRenderer();
		AddRenderer();
		AddRenderer();
		CreateView(true);
		const FVersionedNiagaraEmitter StandardInstance = System->GetEmitterHandle(0).GetInstance();
		TestTrue(TEXT("Reorder standard before save"),
			MoveRenderer(System->GetEmitterHandle(0), StandardInstance.GetEmitterData()->GetRenderers()[0], 2));
		TestTrue(TEXT("Reorder stateless before save"), Move(OriginalOrder[2], 0));
		TArray<FGuid> StandardIds;
		TArray<FGuid> StatelessIds;
		for (UNiagaraRendererProperties* Renderer : StandardInstance.GetEmitterData()->GetRenderers())
		{
			StandardIds.Add(Renderer->GetMergeId());
		}
		for (UNiagaraRendererProperties* Renderer : Renderers())
		{
			StatelessIds.Add(Renderer->GetMergeId());
		}
		Model->Cleanup();
		Model.Reset();
		System->KillAllActiveCompilations();

		const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString MountPoint = TEXT("/RendererReorderTest_") + Suffix + TEXT("/");
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("RendererReorder") / Suffix) + TEXT("/");
		const FString Filename = Directory + TEXT("ReorderSystem.uasset");
		IFileManager::Get().MakeDirectory(*Directory, true);
		FPackageName::RegisterMountPoint(MountPoint, Directory);
		ON_SCOPE_EXIT
		{
			FPackageName::UnRegisterMountPoint(MountPoint, Directory);
			IFileManager::Get().Delete(*Filename);
			IFileManager::Get().DeleteDirectory(*Directory);
		};
		TStrongObjectPtr<UPackage> Package(CreatePackage(*(MountPoint + TEXT("ReorderSystem"))));
		TStrongObjectPtr<UNiagaraSystem> SavedSystem(DuplicateObject<UNiagaraSystem>(System.Get(), Package.Get(), TEXT("ReorderSystem")));
		TArray<UObject*> Objects;
		GetObjectsWithOuter(Package.Get(), Objects, EGetObjectsFlags::IncludeNestedObjects);
		for (UObject* Object : Objects)
		{
			Object->ClearFlags(RF_Transient);
		}
		SavedSystem->SetFlags(RF_Public);
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public;
		SaveArgs.SaveFlags = SAVE_NoError;
		SaveArgs.bSlowTask = false;
		if (!TestTrue(TEXT("Save disposable system"), UPackage::SavePackage(Package.Get(), SavedSystem.Get(), *Filename, SaveArgs)))
		{
			return;
		}
		// Vacate the package name so loading cannot return the existing in-memory system.
		Package->Rename(*(TEXT("/Temp/RendererReorderSaved_") + Suffix), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
		TStrongObjectPtr<UPackage> LoadedPackage(LoadPackage(nullptr, *Filename, LOAD_None));
		UNiagaraSystem* LoadedSystem = LoadedPackage ? FindObject<UNiagaraSystem>(LoadedPackage.Get(), TEXT("ReorderSystem")) : nullptr;
		ON_SCOPE_EXIT
		{
			if (LoadedSystem)
			{
				LoadedSystem->KillAllActiveCompilations();
			}
			if (LoadedPackage)
			{
				ResetLoaders(LoadedPackage.Get());
			}
		};
		if (!TestNotNull(TEXT("Reload system from disk"), LoadedSystem))
		{
			return;
		}
		TestTrue(TEXT("Reload creates a distinct object"), LoadedSystem != SavedSystem.Get());
		if (TestEqual(TEXT("Both emitter handles survive"), LoadedSystem->GetNumEmitters(), 2))
		{
			TArray<FGuid> LoadedStandardIds;
			TArray<FGuid> LoadedStatelessIds;
			for (UNiagaraRendererProperties* Renderer : LoadedSystem->GetEmitterHandle(0).GetInstance().GetEmitterData()->GetRenderers())
			{
				LoadedStandardIds.Add(Renderer->GetMergeId());
			}
			for (UNiagaraRendererProperties* Renderer : LoadedSystem->GetEmitterHandle(1).GetStatelessEmitter()->GetRenderers())
			{
				LoadedStatelessIds.Add(Renderer->GetMergeId());
			}
			TestEqual(TEXT("Standard identity and order persist"), LoadedStandardIds, StandardIds);
			TestEqual(TEXT("Stateless identity and order persist"), LoadedStatelessIds, StatelessIds);
		}
	});
}

#endif
