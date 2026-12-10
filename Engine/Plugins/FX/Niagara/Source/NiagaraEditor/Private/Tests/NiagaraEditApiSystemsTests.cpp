// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraAssetCreation.h"
#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EdGraph/EdGraph.h"
#include "EditApi/NiagaraEditApiSystems.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "ISequencer.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "NiagaraCommon.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterEditorData.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraOverviewNode.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSourceBase.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEditorData.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/NiagaraEditorTestUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraRepeatedComponentGatherTest, "Niagara.Editor.EditApi.Systems.RepeatedComponentGather", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraRepeatedComponentGatherTest::RunTest(const FString& Parameters)
{
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
	Component->SetForceSolo(true);
	Component->SetAutoActivate(false);
	FNiagaraSystemUpdateContext UpdateContext;
	UpdateContext.AddSoloComponent(Component, true);
	TestFalse(TEXT("An idle component leaves the reset immediately"), Component->IsDuringUpdateContextReset());

	Component->SetAutoActivate(true);
	UpdateContext.AddSoloComponent(Component, true);
	Component->SetAutoActivate(false);
	UpdateContext.AddSoloComponent(Component, true);
	TestTrue(TEXT("A second gather preserves the queued reinitialization guard"), Component->IsDuringUpdateContextReset());
	UpdateContext.CommitUpdate();
	TestFalse(TEXT("Committing queued work releases the guard"), Component->IsDuringUpdateContextReset());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraEmitterEditActiveComponentTest, "Niagara.Editor.EditApi.Systems.ActiveComponentAfterExplicitCompile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FNiagaraEmitterEditActiveComponentTest::RunTest(const FString& Parameters)
{
	UNiagaraEmitter* Fountain = LoadObject<UNiagaraEmitter>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!TestNotNull(TEXT("Fountain emitter"), Fountain) || !TestNotNull(TEXT("Editor world"), World))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Fountain));
	System->RequestCompile(false);
	System->WaitForCompilationComplete(true, false);
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(World);
	Component->SetAutoActivate(false);
	Component->SetAsset(System.Get());
	Component->RegisterComponentWithWorld(World);
	Component->Activate(true);
	TestTrue(TEXT("Manual activation starts the system"), Component->IsActive());

	auto CompileAndCheckComponent = [&](const TCHAR* Description)
	{
		TestFalse(TEXT("The asset operation leaves compilation to the caller"), System->HasActiveCompilations());
		System->RequestCompile(false);
		System->WaitForCompilationComplete(true, false);
		if (!Component->IsActive() && Component->IsComponentTickEnabled())
		{
			Component->TickComponent(0.0f, LEVELTICK_All, &Component->PrimaryComponentTick);
		}
		TestTrue(Description, Component->IsActive());
	};

	const FGuid AddedId = UE::Niagara::AssetOperations::AddEmitter(*System, *Fountain, Fountain->GetExposedVersion().VersionGuid);
	CompileAndCheckComponent(TEXT("The manually activated component resumes after adding an emitter"));
	UE::Niagara::AssetOperations::DeleteEmitters(*System, {AddedId});
	CompileAndCheckComponent(TEXT("The manually activated component resumes after removing an emitter"));
	Component->DestroyComponent();
	return true;
}

BEGIN_DEFINE_SPEC(FNiagaraEditApiSystemsSpec, "Niagara.Editor.EditApi.Systems",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UNiagaraEmitter> Source;
	TStrongObjectPtr<UNiagaraEditApiSystems> Api;
END_DEFINE_SPEC(FNiagaraEditApiSystemsSpec)

void FNiagaraEditApiSystemsSpec::Define()
{
	BeforeEach([this]()
	{
		const FString Folder = TEXT("/Game/Automation/NiagaraInspection_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		FText Error;
		System.Reset(UE::Niagara::AssetOperations::CreateSystemAsset(TEXT("NS_Inspection"), Folder, nullptr, Error));
		Api.Reset(NewObject<UNiagaraEditApiSystems>());
		TestNotNull(TEXT("System fixture created"), System.Get());
	});

	AfterEach([this]()
	{
		if (System.IsValid())
		{
			System->KillAllActiveCompilations();
			FAssetRegistryModule::AssetDeleted(System.Get());
			System->ClearFlags(RF_Public | RF_Standalone);
			System->GetOutermost()->SetDirtyFlag(false);
			System->MarkAsGarbage();
		}
		if (Source.IsValid())
		{
			FAssetRegistryModule::AssetDeleted(Source.Get());
			Source->ClearFlags(RF_Public | RF_Standalone);
			Source->GetOutermost()->SetDirtyFlag(false);
			Source->MarkAsGarbage();
			Source.Reset();
		}
		Api.Reset();
		System.Reset();
	});

	It("Returns ordered handle snapshots independent of current membership", [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		TestTrue(TEXT("An empty system is a successful empty result"), Api->GetEmitterHandles(System.Get()).IsEmpty());
		UNiagaraEmitter* FirstEmitter = NewObject<UNiagaraEmitter>(System.Get(), "FirstEmitter");
		UNiagaraEmitter* SecondEmitter = NewObject<UNiagaraEmitter>(System.Get(), "SecondEmitter");
		System->GetEmitterHandles().Emplace(*FirstEmitter, FirstEmitter->GetExposedVersion().VersionGuid);
		System->GetEmitterHandles().Emplace(*SecondEmitter, SecondEmitter->GetExposedVersion().VersionGuid);
		const FGuid FirstId = System->GetEmitterHandles()[0].GetId();
		const FGuid SecondId = System->GetEmitterHandles()[1].GetId();
		const TArray<FNiagaraEmitterHandle> Snapshot = Api->GetEmitterHandles(System.Get());
		if (!TestEqual(TEXT("Both handles returned"), Snapshot.Num(), 2))
		{
			return;
		}
		TestEqual(TEXT("First handle keeps system order and identity"), Snapshot[0].GetId(), FirstId);
		TestEqual(TEXT("Second handle keeps system order and identity"), Snapshot[1].GetId(), SecondId);
		TestEqual(TEXT("Emitter instance is not deep copied"), Snapshot[0].GetInstance().Emitter.Get(), FirstEmitter);
		System->GetEmitterHandles().RemoveAt(0);
		TestEqual(TEXT("Earlier snapshot retains both entries"), Snapshot.Num(), 2);
		const TArray<FNiagaraEmitterHandle> Current = Api->GetEmitterHandles(System.Get());
		if (TestEqual(TEXT("Requery observes removal"), Current.Num(), 1))
		{
			TestEqual(TEXT("Remaining handle identity"), Current[0].GetId(), SecondId);
		}
		TArray<FNiagaraEmitterHandle> EditedCopy = Current;
		EditedCopy.Reset();
		TestEqual(TEXT("Editing a returned array does not alter the system"), System->GetEmitterHandles().Num(), 1);
	});

	It("Borrows the existing scripts without changing authoring or compile state", [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		System->GetOutermost()->SetDirtyFlag(false);
		const bool bNeededCompile = System->NeedsRequestCompile();
		const bool bHadActiveCompilations = System->HasActiveCompilations();
		const int32 TransactionsBefore = GEditor->Trans->GetQueueLength();
		UNiagaraScript* Spawn = Api->GetSystemSpawnScript(System.Get());
		UNiagaraScript* Update = Api->GetSystemUpdateScript(System.Get());
		Api->GetEmitterHandles(System.Get());
		TestNotNull(TEXT("Initialized spawn script"), Spawn);
		TestNotNull(TEXT("Initialized update script"), Update);
		TestEqual(TEXT("Exact native spawn script"), Spawn, System->GetSystemSpawnScript());
		TestEqual(TEXT("Exact native update script"), Update, System->GetSystemUpdateScript());
		TestNotEqual(TEXT("Spawn and update are distinct"), Spawn, Update);
		TestFalse(TEXT("Queries leave package clean"), System->GetOutermost()->IsDirty());
		TestEqual(TEXT("Queries create no transaction"), GEditor->Trans->GetQueueLength(), TransactionsBefore);
		TestEqual(TEXT("Queries do not flush pending compilation"), System->NeedsRequestCompile(), bNeededCompile);
		TestEqual(TEXT("Queries do not wait for active compilation"), System->HasActiveCompilations(), bHadActiveCompilations);
	});

	It("Selects the requested source version without changing the source or a sibling instance", [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		const FString Folder = FPackageName::GetLongPackagePath(System->GetOutermost()->GetName());
		FText Error;
		Source.Reset(UE::Niagara::AssetOperations::CreateEmitterAsset(TEXT("NE_Source"), Folder, nullptr, Error));
		if (!TestNotNull(TEXT("Source asset created"), Source.Get()))
		{
			return;
		}
		Source->bIsInheritable = true;
		Source->EnableVersioning();
		const FNiagaraAssetVersion Exposed = Source->GetExposedVersion();
		const FGuid Other = Source->AddNewVersion(Exposed.MajorVersion, Exposed.MinorVersion + 1);
		System->GetOutermost()->SetDirtyFlag(false);
		const int32 TransactionsBefore = GEditor->Trans->GetQueueLength();
		{
			TGuardValue<TObjectPtr<UNiagaraScriptSourceBase>> MissingGraph(Source->GetLatestEmitterData()->GraphSource, nullptr);
			Api->AddEmitter(System.Get(), Source.Get(), Exposed.VersionGuid);
			TestEqual(TEXT("A source without a graph leaves membership unchanged"), System->GetNumEmitters(), 0);
		}
		Api->AddEmitter(System.Get(), Source.Get(), FGuid::NewGuid());
		TestEqual(TEXT("Unknown version preserves membership"), System->GetNumEmitters(), 0);
		TestFalse(TEXT("Rejected version leaves asset clean"), System->GetOutermost()->IsDirty());
		TestEqual(TEXT("Rejected version preserves undo history"), GEditor->Trans->GetQueueLength(), TransactionsBefore);
		const FNiagaraEmitterHandle Default = Api->AddEmitter(System.Get(), Source.Get(), FGuid(), false);
		const FNiagaraEmitterHandle Explicit = Api->AddEmitter(System.Get(), Source.Get(), Other, false);
		if (!TestNotNull(TEXT("Default instance"), Default.GetEmitterData()) || !TestNotNull(TEXT("Explicit instance"), Explicit.GetEmitterData()))
		{
			return;
		}
		TestEqual(TEXT("Default uses exposed source version"), Default.GetEmitterData()->GetParent().Version, Exposed.VersionGuid);
		TestEqual(TEXT("Explicit source version retained"), Explicit.GetEmitterData()->GetParent().Version, Other);
		TestEqual(TEXT("Parent asset retained"), Explicit.GetEmitterData()->GetParent().Emitter.Get(), Source.Get());
		TestNotEqual(TEXT("Independent instances"), Default.GetInstance().Emitter.Get(), Explicit.GetInstance().Emitter.Get());
		Api->RemoveEmitter(System.Get(), Explicit, false);
		const FNiagaraEmitterHandle Sibling = Api->GetEmitterHandle(System.Get(), Default.GetId());
		if (const FVersionedNiagaraEmitterData* SiblingData = Sibling.GetEmitterData())
		{
			TestEqual(TEXT("Sibling retains version"), SiblingData->GetParent().Version, Exposed.VersionGuid);
		}
		else
		{
			AddError(TEXT("Removing the explicit instance lost the sibling."));
		}
		TestEqual(TEXT("Source exposed version unchanged"), Source->GetExposedVersion().VersionGuid, Exposed.VersionGuid);
	});

	It("Expands authored and live playback ranges on membership changes", [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		const FString Folder = FPackageName::GetLongPackagePath(System->GetOutermost()->GetName());
		FText Error;
		Source.Reset(UE::Niagara::AssetOperations::CreateEmitterAsset(TEXT("NE_Ranged"), Folder, nullptr, Error));
		if (!TestNotNull(TEXT("Source asset created"), Source.Get()))
		{
			return;
		}
		UNiagaraSystemEditorData* SystemData = CastChecked<UNiagaraSystemEditorData>(System->GetEditorData());
		UNiagaraEmitterEditorData* EmitterData = CastChecked<UNiagaraEmitterEditorData>(Source->GetLatestEmitterData()->GetEditorData());
		SystemData->SetPlaybackRange(TRange<float>(0.0f, 5.0f));
		EmitterData->SetPlaybackRange(TRange<float>(-2.0f, 12.0f));
		System->WaitForCompilationComplete();
		const FNiagaraEmitterHandle First = Api->AddEmitter(System.Get(), Source.Get(), FGuid(), false);
		TestTrue(TEXT("First emitter was added without a view model"), First.GetId().IsValid());
		TestEqual(TEXT("System range begins with first emitter"), SystemData->GetPlaybackRange().GetLowerBoundValue(), -2.0f);
		TestEqual(TEXT("System range ends with first emitter"), SystemData->GetPlaybackRange().GetUpperBoundValue(), 12.0f);
		System->WaitForCompilationComplete();
		TestEqual(TEXT("Compiled data includes the added emitter"), System->GetEmitterCompiledData().Num(), 1);
		const FGuid LightweightId = UE::Niagara::AssetOperations::AddStatelessEmitter(*System, NAME_None, false);
		TestTrue(TEXT("Mixed system accepts a lightweight emitter"), LightweightId.IsValid());
		TestEqual(TEXT("Lightweight add retains range start"), SystemData->GetPlaybackRange().GetLowerBoundValue(), -2.0f);
		TestEqual(TEXT("Lightweight add retains range end"), SystemData->GetPlaybackRange().GetUpperBoundValue(), 12.0f);

		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCompileForEdit = false;
		Options.bCanSimulate = false;
		TSharedRef<FNiagaraSystemViewModel> View = MakeShared<FNiagaraSystemViewModel>();
		View->Initialize(*System, Options);
		const float RangeEnd = 20.00001f;
		EmitterData->SetPlaybackRange(TRange<float>(-4.0f, RangeEnd));
		const FNiagaraEmitterHandle Second = Api->AddEmitter(System.Get(), Source.Get(), FGuid(), false);
		TestTrue(TEXT("Second emitter was added with a live view model"), Second.GetId().IsValid());
		TestEqual(TEXT("System range begins with second emitter"), SystemData->GetPlaybackRange().GetLowerBoundValue(), -4.0f);
		TestEqual(TEXT("System range ends with second emitter"), SystemData->GetPlaybackRange().GetUpperBoundValue(), RangeEnd);
		if (TSharedPtr<ISequencer> Sequencer = View->GetSequencer())
		{
			const UMovieScene* MovieScene = Sequencer->GetRootMovieSceneSequence()->GetMovieScene();
			const TRange<FFrameNumber> PlaybackRange = MovieScene->GetPlaybackRange();
			TestTrue(TEXT("Live timeline includes new range end"), MovieScene->GetTickResolution().AsSeconds(PlaybackRange.GetUpperBoundValue()) >= RangeEnd);
		}
		Api->RemoveEmitter(System.Get(), Second, false);
		System->WaitForCompilationComplete();
		TestEqual(TEXT("Compiled data excludes the removed emitter"), System->GetEmitterCompiledData().Num(), 2);
		System->KillAllActiveCompilations();
		View->Cleanup();
	});

	It("Keeps live emitter views and the overview graph aligned across composition edits", [this]()
	{
		if (!System.IsValid())
		{
			return;
		}
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCompileForEdit = false;
		Options.bCanSimulate = false;
		TSharedRef<FNiagaraSystemViewModel> View = MakeShared<FNiagaraSystemViewModel>();
		View->Initialize(*System, Options);
		int32 EmptyBatchNotifications = 0;
		const FDelegateHandle EmptyBatchDelegate = UE::Niagara::AssetOperations::OnPreEmitterListChange().AddLambda([&EmptyBatchNotifications, this](UNiagaraSystem& ChangedSystem)
		{
			EmptyBatchNotifications += &ChangedSystem == System.Get() ? 1 : 0;
		});
		int32 PostChangeCount = 0;
		const FDelegateHandle PostDelegate = UE::Niagara::AssetOperations::OnPostEmitterListChange().AddLambda([&PostChangeCount, this](UNiagaraSystem& ChangedSystem)
		{
			PostChangeCount += &ChangedSystem == System.Get() ? 1 : 0;
		});
		View->DuplicateEmitters({});
		View->DuplicateEmitters({{System->GetPathName(), FGuid::NewGuid()}});
		UE::Niagara::AssetOperations::OnPostEmitterListChange().Remove(PostDelegate);
		TestEqual(TEXT("Stale or empty batches produce no post-change notification"), PostChangeCount, 0);
		UE::Niagara::AssetOperations::OnPreEmitterListChange().Remove(EmptyBatchDelegate);
		TestEqual(TEXT("Empty batch does not release handle views"), EmptyBatchNotifications, 0);
		const FNiagaraEmitterHandle First = Api->AddEmptyEmitter(System.Get(), false);
		const FNiagaraEmitterHandle Second = Api->AddEmptyEmitter(System.Get(), false);
		TestEqual(TEXT("Both handles visible"), View->GetEmitterHandleViewModels().Num(), 2);
		const FVersionedNiagaraEmitterData* Data = First.GetEmitterData();
		if (TestNotNull(TEXT("Empty emitter has initialized version data"), Data))
		{
			TestNull(TEXT("Empty emitter has no parent asset"), Data->GetParent().Emitter.Get());
			TestTrue(TEXT("Empty emitter has no default renderers"), Data->GetRenderers().IsEmpty());
		}
		Api->RemoveEmitter(System.Get(), First, false);
		TestFalse(TEXT("Removed handle view released"), View->GetEmitterHandleViewModelById(First.GetId()).IsValid());
		TestTrue(TEXT("Surviving view resolves after array relocation"), View->GetEmitterHandleViewModelById(Second.GetId()).IsValid());
		const UEdGraph* Overview = CastChecked<UNiagaraSystemEditorData>(System->GetEditorData())->GetSystemOverviewGraph();
		TArray<UNiagaraOverviewNode*> Nodes;
		Overview->GetNodesOfClass(Nodes);
		TestTrue(TEXT("Surviving overview node"), Nodes.ContainsByPredicate([&](const UNiagaraOverviewNode* Node) { return Node->GetEmitterHandleGuid() == Second.GetId(); }));
		TestFalse(TEXT("Removed overview node"), Nodes.ContainsByPredicate([&](const UNiagaraOverviewNode* Node) { return Node->GetEmitterHandleGuid() == First.GetId(); }));
		System->GetOutermost()->SetDirtyFlag(false);
		const int32 Before = GEditor->Trans->GetQueueLength();
		Api->SetEmitterEnabled(System.Get(), Second, Second.GetIsEnabled());
		Api->RenameEmitter(System.Get(), Second, Second.GetName().ToString());
		TestEqual(TEXT("No-op edits preserve undo history"), GEditor->Trans->GetQueueLength(), Before);
		TestFalse(TEXT("No-op edits leave the package clean"), System->GetOutermost()->IsDirty());
		const TSharedPtr<FNiagaraEmitterHandleViewModel> Survivor = View->GetEmitterHandleViewModelById(Second.GetId());
		const FName NumberOnlyRename(Second.GetName(), Second.GetName().GetNumber() + 1);
		Api->RenameEmitter(System.Get(), Second, NumberOnlyRename.ToString());
		TestTrue(TEXT("A rename that changes only the number applies"), System->GetEmitterHandles().ContainsByPredicate([&](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == Second.GetId() && Handle.GetName().IsEqual(NumberOnlyRename, ENameCase::CaseSensitive); }));
		if (TestTrue(TEXT("Surviving view is available for the batch"), Survivor.IsValid()))
		{
			const FName ViewRename(NumberOnlyRename, NumberOnlyRename.GetNumber() + 1);
			Survivor->SetName(ViewRename);
			TestTrue(TEXT("So does one through the handle view"), Survivor->GetName().IsEqual(ViewRename, ENameCase::CaseSensitive));
			int32 ChangingCount = 0;
			const FDelegateHandle ChangingDelegate = UE::Niagara::AssetOperations::OnPreEmitterListChange().AddLambda([&ChangingCount, this](UNiagaraSystem& ChangedSystem)
			{
				ChangingCount += &ChangedSystem == System.Get() ? 1 : 0;
			});
			const FGuid CopyId = UE::Niagara::AssetOperations::CopyEmitterHandle(*System, Second, *System, NAME_None, false, false);
			TestTrue(TEXT("Native copy appended a handle"), CopyId.IsValid());
			TestNull(TEXT("Live handle is detached before batch completion"), Survivor->GetEmitterHandle());
			const FGuid SecondCopyId = UE::Niagara::AssetOperations::CopyEmitterHandle(*System, Second, *System, NAME_None, false, false, false);
			TestTrue(TEXT("Second native copy appended a handle"), SecondCopyId.IsValid());
			TestEqual(TEXT("Batch releases live handles only once"), ChangingCount, 1);
			UE::Niagara::AssetOperations::FinishEmitterListChange(*System);
			UE::Niagara::AssetOperations::OnPreEmitterListChange().Remove(ChangingDelegate);
			TestTrue(TEXT("Batch completion rebuilt the copied handle view"), View->GetEmitterHandleViewModelById(CopyId).IsValid());
			TestTrue(TEXT("Batch completion rebuilt the second handle view"), View->GetEmitterHandleViewModelById(SecondCopyId).IsValid());
		}
		System->KillAllActiveCompilations();
		View->Cleanup();
	});

	It("Returns safe native fallbacks for an absent system", [this]()
	{
		TestTrue(TEXT("Null system has no native handles"), Api->GetEmitterHandles(nullptr).IsEmpty());
		TestNull(TEXT("Null system has no native spawn script"), Api->GetSystemSpawnScript(nullptr));
		TestNull(TEXT("Null system has no native update script"), Api->GetSystemUpdateScript(nullptr));
	});
}

#endif
