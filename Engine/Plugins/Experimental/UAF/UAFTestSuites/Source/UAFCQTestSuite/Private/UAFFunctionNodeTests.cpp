// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "UAFTestsUtilities.h"
#include "UAFTestBlueprintLibrary.h"
#include "CQTest.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextAnimationGraphFactory.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "AnimNextStateTree.h"
#include "AnimNextStateTreeFactory.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "UncookedOnlyUtils.h"

TEST_CLASS(FAssetFunctionNodeTests, "Animation.UAF.Functional")
{
	UUAFRigVMAsset* AnimNextAsset;
	UAssetEditorSubsystem* AssetEditorSubsystem;
	UUAFRigVMAssetEditorData* EditorData;
	URigVMLibraryNode* LibraryNode;
	const FString FunctionName = "NewFunction";

	// These tests create trait-based content.
	// a.UAF.AnimGraph.HideTraitNodes blocks trait-based content by default.
	TOptional<UE::UAF::UncookedOnly::FScopedHideTraitNodesOverride> AllowTraitNodes;

	BEFORE_EACH()
	{
		AllowTraitNodes.Emplace(false);
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	AFTER_EACH()
	{
		AllowTraitNodes.Reset();
	}

	// QMetry Test Case:  UE-TC-18834
	TEST_METHOD(AnimNextAnimationGraph_Create_Function_Node_Pins)
	{		
		TestCommandBuilder
			.Do(TEXT("Create AnimNext Animation Graph Asset"), [&]()
			{
				const TSubclassOf<UUAFAnimGraphFactory> AnimNextAnimGraphFactoryClass = UUAFAnimGraphFactory::StaticClass();
				UObject* factoryObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFAnimGraphFactory>(GetTransientPackage(), AnimNextAnimGraphFactoryClass.Get()), UUAFAnimGraph::StaticClass(), "NewAnimNextAnimationGraph");
				AnimNextAsset = CastChecked<UUAFAnimGraph>(factoryObject);				
				ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
			})
			.Then(TEXT("Create Function Node"), [&]()
			{
				LibraryNode = UAFTestsUtilities::AddFunctionNode(AnimNextAsset);
				ASSERT_THAT(IsNotNull(LibraryNode));
				ASSERT_THAT(AreEqual(FunctionName, LibraryNode->GetNodeTitle()));
			})
			.Then(TEXT("Assert Function Node Creation"), [&]()
			{
				EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData(AnimNextAsset);	
				URigVMController* Controller = CastChecked<IRigVMClientHost>(EditorData)->GetControllerByName(FunctionName);
				ASSERT_THAT(IsNotNull(Controller));
				ASSERT_THAT(IsNotNull(Controller->GetGraph()));				
			})		
			.Then(TEXT("Add Function Node Pins"), [&]()
			{
				const FString PinName = "Argument";
				URigVMPin* InputPin = UAFTestsUtilities::AddPin(AnimNextAsset, LibraryNode, ERigVMPinDirection::Input, PinName);
				URigVMPin* OutputPin =  UAFTestsUtilities::AddPin(AnimNextAsset, LibraryNode, ERigVMPinDirection::Output, PinName);
				ASSERT_THAT(IsNotNull(InputPin));
				ASSERT_THAT(IsNotNull(OutputPin));
			});
	}
	
	// QMetry Test Case:  UE-TC-18831
	TEST_METHOD(Undo_Redo_AnimNextModule_Create_Function_Node)
	{		
		TestCommandBuilder
			.Do(TEXT("Create AnimNext Module Asset"), [&]()
			{
				const TSubclassOf<UUAFSystemFactory> AnimNextModuleFactoryClass = UUAFSystemFactory::StaticClass();
				UObject* factoryObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(GetTransientPackage(), AnimNextModuleFactoryClass.Get()), UUAFSystem::StaticClass(), "NewAnimNextModule");
				AnimNextAsset = CastChecked<UUAFSystem>(factoryObject);				
				ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
			})
			.Then(TEXT("Create Function Node"), [&]()
			{
				LibraryNode = UAFTestsUtilities::AddFunctionNode(AnimNextAsset);
				ASSERT_THAT(IsNotNull(LibraryNode));
				ASSERT_THAT(AreEqual(FunctionName, LibraryNode->GetNodeTitle()));
			})
			.Then(TEXT("Assert Function Node Creation"), [&]()
			{
				EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData(AnimNextAsset);	
				URigVMController* Controller = CastChecked<IRigVMClientHost>(EditorData)->GetControllerByName(FunctionName);
				ASSERT_THAT(IsNotNull(Controller));
				ASSERT_THAT(IsNotNull(Controller->GetGraph()));				
			})
			.Until(TEXT("Execute Undo"), [&]()
			{
				return GEditor->UndoTransaction();
			})	
			.Then(TEXT("Assert Undo Function Node"), [&]()
			{
				URigVMController* Controller = CastChecked<IRigVMClientHost>(EditorData)->GetControllerByName(FunctionName);	
				ASSERT_THAT(IsNull(Controller));
			})
			.Until(TEXT("Execute Redo"), [&]()
			{
				return GEditor->RedoTransaction();
			})
			.Then(TEXT("Assert Redo Function Node"), [&]()
			{
				URigVMController* Controller = CastChecked<IRigVMClientHost>(EditorData)->GetControllerByName(FunctionName);	
				ASSERT_THAT(IsNotNull(Controller));
				ASSERT_THAT(IsNotNull(Controller->GetGraph()));
			});
	}
	
	// QMetry Test Case:  UE-TC-18829
	TEST_METHOD(Undo_Redo_AnimNextAnimationGraph_Create_Function_Node)
	{		
		TestCommandBuilder
			.Do(TEXT("Create AnimNext Animation Graph Asset"), [&]()
			{
				const TSubclassOf<UUAFAnimGraphFactory> AnimNextAnimGraphFactoryClass = UUAFAnimGraphFactory::StaticClass();
				UObject* factoryObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFAnimGraphFactory>(GetTransientPackage(), AnimNextAnimGraphFactoryClass.Get()), UUAFAnimGraph::StaticClass(), "NewAnimNextAnimationGraph");
				AnimNextAsset = CastChecked<UUAFAnimGraph>(factoryObject);				
				ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
			})
			.Then(TEXT("Create Function Node"), [&]()
			{
				LibraryNode = UAFTestsUtilities::AddFunctionNode(AnimNextAsset);
				ASSERT_THAT(IsNotNull(LibraryNode));
				ASSERT_THAT(AreEqual(FunctionName, LibraryNode->GetNodeTitle()));
			})
			.Then(TEXT("Assert Function Node Creation"), [&]()
			{
				EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData(AnimNextAsset);	
				URigVMController* Controller = CastChecked<IRigVMClientHost>(EditorData)->GetControllerByName(FunctionName);
				ASSERT_THAT(IsNotNull(Controller));
				ASSERT_THAT(IsNotNull(Controller->GetGraph()));				
			})
			.Until(TEXT("Execute Undo"), [&]()
			{
				return GEditor->UndoTransaction();
			})	
			.Then(TEXT("Assert Undo Function Node"), [&]()
			{
				URigVMController* Controller = CastChecked<IRigVMClientHost>(EditorData)->GetControllerByName(FunctionName);	
				ASSERT_THAT(IsNull(Controller));
			})
			.Until(TEXT("Execute Redo"), [&]()
			{
				return GEditor->RedoTransaction();
			})
			.Then(TEXT("Assert Redo Function Node"), [&]()
			{
				URigVMController* Controller = CastChecked<IRigVMClientHost>(EditorData)->GetControllerByName(FunctionName);	
				ASSERT_THAT(IsNotNull(Controller));
				ASSERT_THAT(IsNotNull(Controller->GetGraph()));
			});
	}
};

namespace
{
	UUAFSystem* CreateEmptyUAFSystem()
	{
		return CastChecked<UUAFSystem>(UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(GetTransientPackage()), UUAFSystem::StaticClass()));
	}

	UUAFSystem* CreateAssetWithSingleFunction(const FString& InFunctionName, bool bIsPublic)
	{
		UUAFSystem* Asset = CreateEmptyUAFSystem();

		URigVMLibraryNode* FuncNode = UAFTestsUtilities::AddFunctionNode(Asset, InFunctionName);
		UAFTestsUtilities::AddPin(Asset, FuncNode, ERigVMPinDirection::Output, TEXT("ReturnValue"), TEXT("float"), NAME_None, TEXT("0.0"));

		if (bIsPublic)
		{
			UUAFTestBlueprintLibrary::MarkFunctionAsPublic(Asset, FName(InFunctionName));
		}
		else
		{
			UUAFTestBlueprintLibrary::MarkFunctionAsPrivate(Asset, FName(InFunctionName));
		}

		UUAFRigVMAssetLibrary::RecompileVM(Asset);
		return Asset;
	}
}

TEST_CLASS(FAssetFunctionExportTests, "Animation.UAF.Functional")
{
	TEST_METHOD(GetAssetFunctions_EmptyAsset_ReturnsEmptyHeaders)
	{
		TestCommandBuilder
			.Do(TEXT("Asset with no functions yields empty public and empty private exports"), [&]()
			{
				UUAFSystem* Asset = CreateEmptyUAFSystem();
				UUAFRigVMAssetLibrary::RecompileVM(Asset);

				FRigVMGraphFunctionHeaderArray PublicExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PublicExports);

				FRigVMGraphFunctionHeaderArray PrivateExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetPrivateFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PrivateExports);

				ASSERT_THAT(AreEqual(0, PublicExports.Headers.Num()));
				ASSERT_THAT(AreEqual(0, PrivateExports.Headers.Num()));
			});
	}

	TEST_METHOD(GetAssetFunctions_OnlyPrivate_PublicIsEmptyPrivateHasOne)
	{
		TestCommandBuilder
			.Do(TEXT("Asset with only a private function yields empty public and a single private header"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithSingleFunction(TEXT("PrivateOnlyFunction"), false);

				FRigVMGraphFunctionHeaderArray PublicExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PublicExports);

				FRigVMGraphFunctionHeaderArray PrivateExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetPrivateFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PrivateExports);

				ASSERT_THAT(AreEqual(0, PublicExports.Headers.Num()));
				ASSERT_THAT(AreEqual(1, PrivateExports.Headers.Num()));
				ASSERT_THAT(AreEqual(FName(TEXT("PrivateOnlyFunction")), PrivateExports.Headers[0].Name));
			});
	}

	TEST_METHOD(GetAssetFunctions_OnlyPublic_PrivateIsEmptyPublicHasOne)
	{
		TestCommandBuilder
			.Do(TEXT("Asset with only a public function yields a single public header and empty private"), [&]()
			{
				UUAFSystem* Asset = CreateAssetWithSingleFunction(TEXT("PublicOnlyFunction"), true);

				FRigVMGraphFunctionHeaderArray PublicExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PublicExports);

				FRigVMGraphFunctionHeaderArray PrivateExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetPrivateFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PrivateExports);

				ASSERT_THAT(AreEqual(1, PublicExports.Headers.Num()));
				ASSERT_THAT(AreEqual(0, PrivateExports.Headers.Num()));
				ASSERT_THAT(AreEqual(FName(TEXT("PublicOnlyFunction")), PublicExports.Headers[0].Name));
			});
	}

	TEST_METHOD(GetAssetFunctions_MixedPublicAndPrivate_BothCollectionsPopulated)
	{
		TestCommandBuilder
			.Do(TEXT("Asset with one public and one private function yields one header in each export collection"), [&]()
			{
				UUAFSystem* Asset = CreateEmptyUAFSystem();

				URigVMLibraryNode* PublicNode = UAFTestsUtilities::AddFunctionNode(Asset, TEXT("PublicFunction"));
				UAFTestsUtilities::AddPin(Asset, PublicNode, ERigVMPinDirection::Output, TEXT("ReturnValue"), TEXT("float"), NAME_None, TEXT("0.0"));
				UUAFTestBlueprintLibrary::MarkFunctionAsPublic(Asset, TEXT("PublicFunction"));

				URigVMLibraryNode* PrivateNode = UAFTestsUtilities::AddFunctionNode(Asset, TEXT("PrivateFunction"));
				UAFTestsUtilities::AddPin(Asset, PrivateNode, ERigVMPinDirection::Output, TEXT("ReturnValue"), TEXT("float"), NAME_None, TEXT("0.0"));
				UUAFTestBlueprintLibrary::MarkFunctionAsPrivate(Asset, TEXT("PrivateFunction"));

				UUAFRigVMAssetLibrary::RecompileVM(Asset);

				FRigVMGraphFunctionHeaderArray PublicExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PublicExports);

				FRigVMGraphFunctionHeaderArray PrivateExports;
				UE::UAF::UncookedOnly::FUtils::GetAssetPrivateFunctions(UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset), PrivateExports);

				ASSERT_THAT(AreEqual(1, PublicExports.Headers.Num()));
				ASSERT_THAT(AreEqual(1, PrivateExports.Headers.Num()));
				ASSERT_THAT(AreEqual(FName(TEXT("PublicFunction")), PublicExports.Headers[0].Name));
				ASSERT_THAT(AreEqual(FName(TEXT("PrivateFunction")), PrivateExports.Headers[0].Name));
			});
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
