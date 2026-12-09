// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommonConversationGraphModule.h"

#include "Containers/Ticker.h"
#include "ConversationDatabase.h"
#include "ConversationCompiler.h"
#include "ConversationGraph.h"
#include "ConversationGraphUtilsInternal.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/CoreRedirects.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#endif

DEFINE_LOG_CATEGORY(LogCommonConversationGraph);

#define LOCTEXT_NAMESPACE "CommonConversationEditor"

void FCommonConversationGraphModule::StartupModule()
{
	UPackage::PreSavePackageWithContextEvent.AddRaw(this, &FCommonConversationGraphModule::HandlePreSavePackage);

#if WITH_EDITOR
	UE::Editor::PIE::OnBegin.AddRaw(this, &FCommonConversationGraphModule::HandleBeginPIE);
	checkf(!UConversationDatabase::OnRecompileRequested().IsBound(), TEXT("another module already handles database recompiles"));
	UConversationDatabase::OnRecompileRequested().BindRaw(this, &FCommonConversationGraphModule::HandleRecompileRequested);
#endif

	TArray<FCoreRedirect> Redirects;
	Redirects.Emplace(ECoreRedirectFlags::Type_Package, TEXT("/Script/CommonDialogueGraph"), TEXT("/Script/CommonConversationGraph"));
	FCoreRedirects::AddRedirectList(Redirects, TEXT("CommonConversationGraph"));
}

void FCommonConversationGraphModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.

	UPackage::PreSavePackageWithContextEvent.RemoveAll(this);

#if WITH_EDITOR
	UE::Editor::PIE::OnBegin.RemoveAll(this);
	UConversationDatabase::OnRecompileRequested().Unbind();
	if (PendingRecompileTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PendingRecompileTicker);
		PendingRecompileTicker.Reset();
	}
#endif
}

void FCommonConversationGraphModule::HandleRecompileRequested(UConversationDatabase& Database)
{
	// PostDuplicate runs on the database before its graphs and node instances get their own PostDuplicate and PostLoad,
	// so the compile, which reads them, waits for the tick after the duplication returns
	check(IsInGameThread());
	PendingRecompiles.AddUnique(&Database);
	if (!PendingRecompileTicker.IsValid())
	{
		PendingRecompileTicker = FTSTicker::GetCoreTicker().AddTicker(TEXT("ConversationRecompileAfterDuplicate"), 0.0f, [this](float)
		{
			RecompilePendingDatabases();
			return false;
		});
	}
}

void FCommonConversationGraphModule::RecompilePendingDatabases()
{
	PendingRecompileTicker.Reset();
	const TArray<TWeakObjectPtr<UConversationDatabase>> Pending = MoveTemp(PendingRecompiles);
	for (const TWeakObjectPtr<UConversationDatabase>& WeakDatabase : Pending)
	{
		if (UConversationDatabase* Database = WeakDatabase.Get())
		{
			UE::ConversationGraph::RecompileFromSourceGraphs(*Database);
		}
	}
}

void FCommonConversationGraphModule::HandlePreSavePackage(UPackage* Package, FObjectPreSaveContext ObjectSaveContext)
{
	TArray<UObject*> Objects;
	GetObjectsWithPackage(Package, Objects, EGetObjectsFlags::None);
	for (UObject* RootPackageObject : Objects)
	{
		if (UConversationDatabase* Database = Cast<UConversationDatabase>(RootPackageObject))
		{
			FConversationCompiler::RebuildBank(Database);
		}
	}
}

void FCommonConversationGraphModule::HandleBeginPIE(bool bIsSimulating)
{
	FConversationCompiler::ScanAndRecompileOutOfDateCompiledConversations();
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FCommonConversationGraphModule, CommonConversationGraph)
