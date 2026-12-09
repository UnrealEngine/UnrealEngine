// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Misc/Guid.h"
#include "NiagaraEmitter.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraEmitterChangeIdAfterLoadTest, "System.Plugins.Niagara.DeterministicIds.EmitterChangeIdSetAfterLoadIsStable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraEmitterChangeIdAfterLoadTest::RunTest(const FString& Parameters)
{
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEmitterIdTest_%s"), *FGuid::NewGuid().ToString()));
	auto LoadEmitterWithoutChangeId = [Package]()
	{
		// A new emitter has no ChangeId, like saved data without one; loads call UpdateEmitterAfterLoad from OnAssetLoaded.
		UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(Package, FName("Emitter"));
		Emitter->UpdateEmitterAfterLoad();
		const FGuid ChangeId = Emitter->GetChangeId();
		Emitter->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Emitter->MarkAsGarbage();
		return ChangeId;
	};

	const FGuid FirstChangeId = LoadEmitterWithoutChangeId();
	TestTrue(TEXT("UpdateEmitterAfterLoad sets a missing ChangeId"), FirstChangeId.IsValid());
	TestEqual(TEXT("An emitter loaded without a ChangeId gets the same one at the same path"), LoadEmitterWithoutChangeId(), FirstChangeId);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
