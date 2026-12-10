// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CharacterEditTextureSynthesisToolTestTypes.h"
#include "CharacterEditToolsLatentTestSteps.h"
#include "ResourceSource.h"
#include "TextureSynthesisSession.h"
#include "Tools/MaterialEditing/CharacterTextureSynthesisModelSettings.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

/**
 * FTextureSynthesisSession released, and another one loading again, while their model loads, with a garbage collection
 * in between: the TS config asset of the load stays alive while the load runs (the session holds it, and the load's model
 * source) even with no other reference, every future is set (the released session's at once, the replaced load's with its
 * message), the session that loads again becomes ready, and once no load runs the asset is collected.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTextureSynthesisSessionReleaseDuringLoadTest,
	"CharacterCreationTools.TextureSynthesis.SessionReleaseDuringLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTextureSynthesisSessionReleaseDuringLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::TextureSynthesisToolTests;
	using UE::CharacterEditToolsEditor::Tests::FLatentTestSteps;

	if (!UE::TextureSynthesis::GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set, which every session loads; skipping."));
		return true;
	}

	struct FState
	{
		TWeakObjectPtr<UCharacterEditTextureSynthesisToolSecondTestConfig> Model;
		FCharacterTextureSynthesisModelSettings Settings;
		TSharedPtr<UE::TextureSynthesis::FTextureSynthesisSession> Released;
		TFuture<FText> ReleasedInitialized;
		TSharedPtr<UE::TextureSynthesis::FTextureSynthesisSession> Reinitialized;
		TFuture<FText> FirstInitialized;
		TFuture<FText> SecondInitialized;
		int32 LoadsEndedBefore = 0;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	{
		// Only the sessions' loads keep the model alive once this scope ends.
		TStrongObjectPtr<UCharacterEditTextureSynthesisToolSecondTestConfig> Model(NewObject<UCharacterEditTextureSynthesisToolSecondTestConfig>(GetTransientPackage()));
		FString Error;
		if (!TestTrue(FString::Printf(TEXT("The fake model imports (%s)"), *Error), Model->ImportFakeModel(TEXT("v1"), Error)))
		{
			return false;
		}
		State->Model = Model.Get();
		State->Settings.Model = Model.Get();
		State->Settings.Options.InitializeAs<FCharacterEditTextureSynthesisToolTestOptions>();

		GetFakeModelLog().LoadSeconds = 0.5f;
		State->LoadsEndedBefore = GetFakeModelLog().NumLoadsEnded.load();
		State->Released = UE::TextureSynthesis::FTextureSynthesisSession::Create();
		State->ReleasedInitialized = State->Released->StartLoadAsync(Model.Get(), FConstStructView(State->Settings.Options));
		State->Reinitialized = UE::TextureSynthesis::FTextureSynthesisSession::Create();
		State->FirstInitialized = State->Reinitialized->StartLoadAsync(Model.Get(), FConstStructView(State->Settings.Options));
	}

	TestTrue(TEXT("The models load on their tasks"), !State->ReleasedInitialized.IsReady() && !State->FirstInitialized.IsReady());
	State->Released.Reset();
	TestTrue(TEXT("A session released while its model loads sets its future at once"), State->ReleasedInitialized.IsReady()
		&& State->ReleasedInitialized.Get().ToString() == TEXT("The texture synthesis session was released"));
	State->SecondInitialized = State->Reinitialized->StartLoadAsync(State->Model.Get(), FConstStructView(State->Settings.Options));
	TestTrue(TEXT("A load replaced while its model loads sets its future at once"), State->FirstInitialized.IsReady()
		&& State->FirstInitialized.Get().ToString() == TEXT("A newer load of the texture synthesis session replaced this one"));
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("The loads keep their TS config asset alive through a garbage collection"), State->Model.IsValid());

	const TSharedRef<FLatentTestSteps> Steps = MakeShared<FLatentTestSteps>(*this);
	Steps->WaitUntil(TEXT("the session that loads again is ready"), [State] { return State->SecondInitialized.IsReady(); })
		.Do([this, State]
		{
			TestTrue(FString::Printf(TEXT("The session that loads again loads the model (%s)"), *State->SecondInitialized.Get().ToString()),
				State->SecondInitialized.Get().IsEmpty() && State->Reinitialized->IsReady());
			State->Reinitialized.Reset();
		})
		// The released session's, the replaced load's and the new load's model loads.
		.WaitUntil(TEXT("every load has ended"), [State] { return GetFakeModelLog().NumLoadsEnded.load() - State->LoadsEndedBefore >= 3; })
		.WaitFor(0.2)
		.Do([this, State]
		{
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			TestFalse(TEXT("Once no load runs, nothing keeps the TS config asset"), State->Model.IsValid());
		})
		.Finally([State]
		{
			GetFakeModelLog().LoadSeconds = 0.0f;
			State->Released.Reset();
			State->Reinitialized.Reset();
		});
	FLatentTestSteps::Enqueue(Steps);
	return true;
}

#endif
