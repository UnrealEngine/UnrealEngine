// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNextRigVMAssetSchema.h"
#include "AnimNode/UAFAnimTree_EditorData.h"
#include "RigVMModel/RigVMClient.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UObject/Package.h"

namespace UE::UAF::AnimNode::Tests
{
	// UE-398831: "Add Function" on an AnimTree saved before its factory initialized the editor data crashed in
	// URigVMController::GetSchema. The asset had no function library, so GetOrCreateController returned null and
	// AddFunction called AddFunctionToLibrary on it. AddFunction must create the missing library and add the function.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTree_AddFunctionCreatesMissingFunctionLibrary, "Animation.AnimNext.Editor.AnimTree.AddFunctionCreatesMissingFunctionLibrary", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTree_AddFunctionCreatesMissingFunctionLibrary::RunTest(const FString& InParameters)
	{
		UUAFAnimTree* Asset = NewObject<UUAFAnimTree>(GetTransientPackage(), NAME_None, RF_Transient);
		UUAFAnimTree_EditorData* EditorData = NewObject<UUAFAnimTree_EditorData>(Asset, TEXT("EditorData"), RF_Transient);
		Asset->SetEditorData(EditorData);

		// Loading restores the schema and the client host, but creates no function library
		IRigVMClientHost* ClientHost = EditorData;
		FRigVMClient* Client = ClientHost->GetRigVMClient();
		Client->SetDefaultSchemaClass(UUAFRigVMAssetSchema::StaticClass());
		Client->SetOuterClientHost(EditorData, TEXT("RigVMClient"));

		if (!TestNull(TEXT("The asset starts without a function library"), ClientHost->GetLocalFunctionLibrary()))
		{
			return false;
		}

		const URigVMLibraryNode* Function = EditorData->AddFunction(TEXT("NewFunction"), /*bInMutable*/ true, /*bInSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
		TestNotNull(TEXT("AddFunction returns the new function"), Function);
		TestNotNull(TEXT("AddFunction creates the function library"), ClientHost->GetLocalFunctionLibrary());

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
