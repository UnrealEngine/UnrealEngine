// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "UAFTestsUtilities.h"
#include "CQTest.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "AnimNextFunctionReference.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextAnimationGraphFactory.h"
#include "Graph/RigUnit_AnimNextTraitStack.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMPin.h"
#include "UAFTestBlueprintLibrary.h"
#include "UAFTestBindableTraitData.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "UncookedOnlyUtils.h"
#include "AssetToolsModule.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "PackageTools.h"
#include "UObject/ReferenceChainSearch.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

// Exercises the FBindableBool public API (SetBinding, ClearBinding, Value mutation)
// and verifies the exported text changes are properly detected by the RigVM controller.
//
// The trait system decomposes FBindableBool into a ConstantValue sub-pin via the
// latent property system. This test verifies both:
//  - Direct constant value manipulation through the sub-pin
//  - The FBindableBool public API produces correctly differentiated export text,
//    which is the mechanism the RigVM controller uses for change detection
//
// Also hosts the UE-387884 regression tests: trait pin defaults holding a function binding
// stamped with the legacy variant Guid must be re-stamped to the identity Guid on load.
TEST_CLASS(FBindableValueTraitPinTests, "Animation.UAF.Functional")
{
	UUAFAnimGraph* AnimNextAnimationGraph = nullptr;
	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;
	URigVMController* Controller = nullptr;
	URigVMGraph* ControllerGraph = nullptr;
	const FString TraitStackNodeName = TEXT("AnimNextTraitStack");
	const FString TestTraitName = TEXT("FTestBindableTrait");
	const FString BoolPinName = GET_MEMBER_NAME_STRING_CHECKED(FUAFTestBindableTraitSharedData, bTestBool);
	// ConstantValue is private on FBindableBool -- validated via FindPin at runtime
	const FString ConstantValueName = TEXT("ConstantValue");

	BEFORE_EACH()
	{
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	AFTER_EACH()
	{
		// Cleanup for the save/reload test: drop the package and its file on disk
		if (!SavedPackageName.IsEmpty())
		{
			ReloadedPackage = nullptr;
			if (UPackage* LeftoverPackage = FindPackage(nullptr, *SavedPackageName))
			{
				UPackageTools::UnloadPackages({ LeftoverPackage });
			}
			if (!SavedPackageFileName.IsEmpty())
			{
				IFileManager::Get().Delete(*SavedPackageFileName);
			}
			SavedPackageName.Reset();
			SavedPackageFileName.Reset();
		}
	}

	// Verifies that the FBindableBool public API (SetBinding, ClearBinding)
	// produces export text where each distinct binding state maps to a unique
	// string. This is the core property the RigVM controller depends on: it
	// compares exported text to detect changes (RigVMController.cpp
	// SetPinDefaultValue). Without the always-emit __Binding=() marker,
	// clearing a binding would produce text identical to the original unbound
	// state, and the controller would silently discard the change.
	//
	// Uses ConstantValue=true (non-default) because ExportTextItem's internal
	// self-comparison technique (passes this as both Value and Defaults) relies
	// on sub-property values being non-default to survive the ExportText_Direct
	// Identical check. The LLT BindableValueSerializationTests follow the same
	// pattern.
	TEST_METHOD(FBindableBool_PublicAPI_ExportTextDiffersPerState)
	{
		TestCommandBuilder
			.Do(TEXT("Verify export text differs for each FBindableBool state"), [&]()
			{
				const UScriptStruct* BoolStruct = FBindableBool::StaticStruct();
				ASSERT_THAT(IsNotNull(BoolStruct));

				FUAFPropertyBinding TestBinding;
				TestBinding.SourceType = EUAFBindingSourceType::Variable;

				// --- State 1: unbound (ConstantValue=true, no binding) ---
				FBindableBool Unbound(true);

				// --- State 2: bound (ConstantValue=true, binding set) ---
				FBindableBool Bound(true);
				Bound.SetBinding(TestBinding);
				ASSERT_THAT(IsTrue(Bound.HasBinding()));

				// --- State 3: cleared (ConstantValue=true, binding set then cleared) ---
				FBindableBool Cleared(true);
				Cleared.SetBinding(TestBinding);
				Cleared.ClearBinding();
				ASSERT_THAT(IsFalse(Cleared.HasBinding()));

				// Export each state to text via UScriptStruct::ExportText, which
				// dispatches to FBindableBool::ExportTextItem (native override).
				// This is the same path the RigVM uses to serialize pin values.
				FString UnboundText, BoundText, ClearedText;
				BoolStruct->ExportText(UnboundText, &Unbound, nullptr, nullptr, 0, nullptr, true);
				BoolStruct->ExportText(BoundText, &Bound, nullptr, nullptr, 0, nullptr, true);
				BoolStruct->ExportText(ClearedText, &Cleared, nullptr, nullptr, 0, nullptr, true);

				// The RigVM controller compares pin text via string equality:
				//   if (InPin->GetDefaultValue() != ClampedDefaultValue)
				// Each distinct binding state must produce unique text so the
				// controller detects every transition.

				// Setting a binding must produce different text from unbound
				ASSERT_THAT(IsTrue(UnboundText != BoundText));

				// Clearing a binding must produce different text from bound state
				ASSERT_THAT(IsTrue(ClearedText != BoundText));

				// Both unbound and cleared should contain __Binding=() -- the
				// always-emit empty marker that ensures change detection works
				ASSERT_THAT(IsTrue(UnboundText.Contains(TEXT("__Binding=()"))));
				ASSERT_THAT(IsTrue(ClearedText.Contains(TEXT("__Binding=()"))));

				// The bound text must contain binding data, not just the empty marker
				ASSERT_THAT(IsTrue(BoundText.Contains(TEXT("__Binding="))));
				ASSERT_THAT(IsFalse(BoundText.Contains(TEXT("__Binding=()"))));
			});
	}

	// Verifies that FBindableBool on a trait pin round-trips constant value
	// changes through the RigVM controller's SetPinDefaultValue /
	// GetDefaultValue. With GENERATE_TRAIT_LATENT_PROPERTIES, the trait system
	// decomposes FBindableBool into a ConstantValue sub-pin for the literal
	// bool value.
	//
	// Covers both directions of propagation that the controller supports:
	//  - sub-pin SetPinDefaultValue: writes the sub-pin's stored default
	//  - parent SetPinDefaultValue with the full FBindableBool text: decomposes
	//    into sub-pins (RigVMController.cpp SetPinDefaultValue / IsStruct branch).
	//    This is the path the editor customization drives via NotifyPostChange
	//    on the parent property handle.
	// The opposite direction -- sub-pin write aggregating back into the parent's
	// stored DefaultValue -- is not supported by RigVM for structs with native
	// ExportTextItem/ImportTextItem (RigVMPin.cpp GetDefaultValue short-circuits
	// to the verbatim stored DefaultValue), so it is intentionally not asserted.
	TEST_METHOD(FBindableBool_RoundTripThroughController)
	{
		TestCommandBuilder
			.Do(TEXT("Create AnimNext Animation Graph Asset"), [&]()
			{
				CreateAnimNextAnimationGraph();
			})
			.Then(TEXT("Create a Trait Stack node"), [&]()
			{
				CreateTraitStackNode();
			})
			.Then(TEXT("Add test trait with FBindableBool"), [&]()
			{
				const FString SharedDataPath = FUAFTestBindableTraitSharedData::StaticStruct()->GetPathName();
				const FString Properties = FString::Printf(
					TEXT("(DecoratorSharedDataStruct=\"/Script/CoreUObject.ScriptStruct'%s'\",Name=\"%s\")"),
					*SharedDataPath, *TestTraitName);

				const FName TraitName = Controller->AddTrait(
					FName(*TraitStackNodeName),
					FName(TEXT("/Script/AnimNextAnimGraph.RigDecorator_AnimNextCppDecorator")),
					FName(*TestTraitName),
					Properties);
				ASSERT_THAT(IsTrue(TraitName.ToString().Equals(TestTraitName)));
			})
			.Then(TEXT("Verify bTestBool pin has ConstantValue sub-pin with expected default"), [&]()
			{
				URigVMNode* StackNode = ControllerGraph->FindNodeByName(FName(*TraitStackNodeName));
				ASSERT_THAT(IsNotNull(StackNode));

				const FString BoolPinPath = FString::Printf(TEXT("%s.%s"), *TestTraitName, *BoolPinName);
				URigVMPin* BoolPin = StackNode->FindPin(BoolPinPath);
				ASSERT_THAT(IsNotNull(BoolPin));

				// Latent property decomposition creates sub-pins
				ASSERT_THAT(IsTrue(BoolPin->GetSubPins().Num() > 0));

				const FString ConstantValuePath = FString::Printf(TEXT("%s.%s.%s"), *TestTraitName, *BoolPinName, *ConstantValueName);
				URigVMPin* ConstantValuePin = StackNode->FindPin(ConstantValuePath);
				ASSERT_THAT(IsNotNull(ConstantValuePin));

				ASSERT_THAT(IsTrue(ConstantValuePin->GetDefaultValue() == TEXT("False")));
			})
			.Then(TEXT("Set ConstantValue to True via controller and verify round-trip"), [&]()
			{
				URigVMNode* StackNode = ControllerGraph->FindNodeByName(FName(*TraitStackNodeName));
				const FString ConstantValuePath = FString::Printf(TEXT("%s.%s.%s"), *TestTraitName, *BoolPinName, *ConstantValueName);
				URigVMPin* ConstantValuePin = StackNode->FindPin(ConstantValuePath);
				ASSERT_THAT(IsNotNull(ConstantValuePin));

				const FString ExpectedText = TEXT("True");

				ASSERT_THAT(IsTrue(Controller->SetPinDefaultValue(ConstantValuePin->GetPinPath(), ExpectedText)));
				ASSERT_THAT(IsTrue(ConstantValuePin->GetDefaultValue() == ExpectedText));
			})
			.Then(TEXT("Set ConstantValue back to False via controller and verify round-trip"), [&]()
			{
				URigVMNode* StackNode = ControllerGraph->FindNodeByName(FName(*TraitStackNodeName));
				const FString ConstantValuePath = FString::Printf(TEXT("%s.%s.%s"), *TestTraitName, *BoolPinName, *ConstantValueName);
				URigVMPin* ConstantValuePin = StackNode->FindPin(ConstantValuePath);
				ASSERT_THAT(IsNotNull(ConstantValuePin));

				const FString ExpectedText = TEXT("False");

				ASSERT_THAT(IsTrue(Controller->SetPinDefaultValue(ConstantValuePin->GetPinPath(), ExpectedText)));
				ASSERT_THAT(IsTrue(ConstantValuePin->GetDefaultValue() == ExpectedText));
			})
			.Then(TEXT("Set parent pin default and verify sub-pin reflects change"), [&]()
			{
				URigVMNode* StackNode = ControllerGraph->FindNodeByName(FName(*TraitStackNodeName));
				ASSERT_THAT(IsNotNull(StackNode));

				const FString BoolPinPath = FString::Printf(TEXT("%s.%s"), *TestTraitName, *BoolPinName);
				URigVMPin* BoolPin = StackNode->FindPin(BoolPinPath);
				ASSERT_THAT(IsNotNull(BoolPin));

				// The production path (UAFBindableValueCustomization) mutates raw data and
				// fires NotifyPostChange on the parent property handle, which routes back
				// to the controller as a parent-pin SetPinDefaultValue with the full
				// FBindableBool text. SetPinDefaultValue's IsStruct branch decomposes
				// that text and writes each member into its sub-pin.
				const FString FullText = TEXT("(ConstantValue=True,__Binding=())");
				ASSERT_THAT(IsTrue(Controller->SetPinDefaultValue(BoolPin->GetPinPath(), FullText)));

				const FString ConstantValuePath = FString::Printf(TEXT("%s.%s.%s"), *TestTraitName, *BoolPinName, *ConstantValueName);
				URigVMPin* ConstantValuePin = StackNode->FindPin(ConstantValuePath);
				ASSERT_THAT(IsNotNull(ConstantValuePin));
				ASSERT_THAT(IsTrue(ConstantValuePin->GetDefaultValue() == TEXT("True")));
			});
	}

	// Verifies that FBindableBool binding state round-trips through text
	// export/import. Exercises SetBinding/ClearBinding with UScriptStruct
	// ExportText/ImportText -- the same serialization path the RigVM uses
	// for pin default values and the editor customization triggers via
	// NotifyPostChange.
	//
	// This test proves that:
	//  - Binding data survives ExportText -> ImportText round-trip
	//  - HasBinding() and GetBinding() return the correct state after import
	//  - Each distinct binding state produces unique export text
	TEST_METHOD(FBindableBool_BindingTextSerializationRoundTrip)
	{
		TestCommandBuilder
			.Do(TEXT("Export, import, and verify binding round-trip for each state"), [&]()
			{
				const UScriptStruct* BoolStruct = FBindableBool::StaticStruct();
				ASSERT_THAT(IsNotNull(BoolStruct));

				FUAFPropertyBinding TestBinding;
				TestBinding.SourceType = EUAFBindingSourceType::Variable;

				// --- State 1: bound (ConstantValue=true, binding set) ---
				FBindableBool Bound(true);
				Bound.SetBinding(TestBinding);

				FString BoundText;
				BoolStruct->ExportText(BoundText, &Bound, nullptr, nullptr, 0, nullptr, true);
				ASSERT_THAT(IsTrue(BoundText.Contains(TEXT("__Binding="))));
				ASSERT_THAT(IsFalse(BoundText.Contains(TEXT("__Binding=()"))));

				// Import bound text into a fresh instance via UScriptStruct::ImportText
				// (dispatches to native ImportTextItem for STRUCT_ImportTextItemNative)
				FBindableBool ImportedBound;
				ASSERT_THAT(IsNotNull(BoolStruct->ImportText(*BoundText, &ImportedBound, nullptr, 0, nullptr, BoolStruct->GetName())));
				ASSERT_THAT(IsTrue(ImportedBound.HasBinding()));
				ASSERT_THAT(IsTrue(ImportedBound.GetConstantValue() == true));

				// Verify the imported binding matches the original
				const FUAFPropertyBinding* ImportedBinding = ImportedBound.GetBinding();
				ASSERT_THAT(IsNotNull(ImportedBinding));
				ASSERT_THAT(IsTrue(ImportedBinding->SourceType == EUAFBindingSourceType::Variable));

				// --- State 2: cleared (ConstantValue=true, binding cleared) ---
				FBindableBool Cleared(true);
				Cleared.SetBinding(TestBinding);
				Cleared.ClearBinding();

				FString ClearedText;
				BoolStruct->ExportText(ClearedText, &Cleared, nullptr, nullptr, 0, nullptr, true);
				ASSERT_THAT(IsTrue(ClearedText.Contains(TEXT("__Binding=()"))));

				// Import cleared text
				FBindableBool ImportedCleared;
				ASSERT_THAT(IsNotNull(BoolStruct->ImportText(*ClearedText, &ImportedCleared, nullptr, 0, nullptr, BoolStruct->GetName())));
				ASSERT_THAT(IsFalse(ImportedCleared.HasBinding()));
				ASSERT_THAT(IsTrue(ImportedCleared.GetConstantValue() == true));

				// --- State 3: unbound (ConstantValue=true, never had binding) ---
				FBindableBool Unbound(true);
				FString UnboundText;
				BoolStruct->ExportText(UnboundText, &Unbound, nullptr, nullptr, 0, nullptr, true);

				// Each binding state must produce unique export text so that
				// the RigVM controller's text comparison detects every transition
				ASSERT_THAT(IsTrue(BoundText != UnboundText));
				ASSERT_THAT(IsTrue(BoundText != ClearedText));
			});
	}

	// Regression coverage for UE-387884: a trait pin default holding a function binding stamped
	// with the legacy variant Guid is rewritten to the identity Guid by the load-time fixup.
	TEST_METHOD(FBindableBool_StaleVariantGuidInPinDefault_ReStampedByLoadFixup)
	{
		TestCommandBuilder
			.Do(TEXT("Create an asset with a public parameterless function"), [&]()
			{
				FunctionAsset = CastChecked<UUAFSystem>(
					UAFTestsUtilities::CreateFactoryObject(
						NewObject<UUAFSystemFactory>(GetTransientPackage()),
						UUAFSystem::StaticClass()));
				ASSERT_THAT(IsNotNull(FunctionAsset));

				URigVMLibraryNode* FuncNode = UAFTestsUtilities::AddFunctionNode(FunctionAsset, TEXT("GetBool"));
				UAFTestsUtilities::AddPin(FunctionAsset, FuncNode, ERigVMPinDirection::Output,
					TEXT("ReturnValue"), TEXT("bool"), NAME_None, TEXT("true"));
				UUAFTestBlueprintLibrary::MarkFunctionAsPublic(FunctionAsset, TEXT("GetBool"));
				UUAFTestBlueprintLibrary::RecompileVM(FunctionAsset);

				const FAnimNextFunctionReference NameReference = FAnimNextFunctionReference::FromEventName(
					UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(TEXT("GetBool")), FunctionAsset);
				FunctionHeader = UE::UAF::UncookedOnly::FUtils::ResolveFunctionHeader(NameReference);
				ASSERT_THAT(IsTrue(FunctionHeader.IsValid()));
				ASSERT_THAT(IsTrue(FunctionHeader.Variant.Guid.IsValid()));
				ASSERT_THAT(IsTrue(FunctionHeader.Variant.Guid != FunctionHeader.LibraryPointer.GetGuid()));
			})
			.Then(TEXT("Create AnimNext Animation Graph Asset"), [&]()
			{
				CreateAnimNextAnimationGraph();
			})
			.Then(TEXT("Create a Trait Stack node"), [&]()
			{
				CreateTraitStackNode();
			})
			.Then(TEXT("Add test trait with FBindableBool"), [&]()
			{
				const FString SharedDataPath = FUAFTestBindableTraitSharedData::StaticStruct()->GetPathName();
				const FString Properties = FString::Printf(
					TEXT("(DecoratorSharedDataStruct=\"/Script/CoreUObject.ScriptStruct'%s'\",Name=\"%s\")"),
					*SharedDataPath, *TestTraitName);

				const FName TraitName = Controller->AddTrait(
					FName(*TraitStackNodeName),
					FName(TEXT("/Script/AnimNextAnimGraph.RigDecorator_AnimNextCppDecorator")),
					FName(*TestTraitName),
					Properties);
				ASSERT_THAT(IsTrue(TraitName.ToString().Equals(TestTraitName)));
			})
			.Then(TEXT("Write a stale variant-Guid function binding into the pin default"), [&]()
			{
				URigVMPin* BoolPin = FindTestTraitBoolPin();
				ASSERT_THAT(IsNotNull(BoolPin));

				// Recreate what FromHeader produced before the fix: a reference carrying the variant Guid
				FRigVMGraphFunctionHeader StaleHeader = FunctionHeader;
				StaleHeader.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), FunctionHeader.Variant.Guid);

				FUAFPropertyBinding Binding;
				Binding.SourceType = EUAFBindingSourceType::Function;
				Binding.SourceFunction = FAnimNextFunctionReference::FromHeader(StaleHeader, FunctionAsset);

				FBindableBool Bound(true);
				Bound.SetBinding(MoveTemp(Binding));

				FString BoundText;
				FBindableBool::StaticStruct()->ExportText(BoundText, &Bound, nullptr, nullptr, 0, nullptr, true);
				ASSERT_THAT(IsTrue(Controller->SetPinDefaultValue(BoolPin->GetPinPath(), BoundText)));
				ASSERT_THAT(IsTrue(BoolPin->GetDefaultValue().Contains(FunctionHeader.Variant.Guid.ToString())));
			})
			.Then(TEXT("Run the load fixup and verify the pin default holds the identity Guid"), [&]()
			{
				UUAFTestBlueprintLibrary::ReStampStaleFunctionReferencesOnLoad(AnimNextAnimationGraph);

				URigVMPin* BoolPin = FindTestTraitBoolPin();
				ASSERT_THAT(IsNotNull(BoolPin));

				const FString FixedText = BoolPin->GetDefaultValue();
				ASSERT_THAT(IsTrue(FixedText.Contains(FunctionHeader.LibraryPointer.GetGuid().ToString())));
				ASSERT_THAT(IsFalse(FixedText.Contains(FunctionHeader.Variant.Guid.ToString())));
			});
	}

	// Regression coverage for UE-387884 through the real load path: saves a graph whose pin default
	// holds a variant-Guid reference, unloads it, reloads it from disk, and verifies HandlePackageDone
	// re-stamped the pin default to the identity Guid without any direct fixup call.
	TEST_METHOD(FBindableBool_StaleVariantGuidInPinDefault_ReStampedOnPackageReload)
	{
		TestCommandBuilder
			.Do(TEXT("Create a savable anim graph asset hosting a public function"), [&]()
			{
				// Editors left open by earlier tests hold references that would defeat the purge below
				AssetEditorSubsystem->CloseAllAssetEditors();

				// /Temp packages are memory-only for the package loader, so create the asset under
				// /Game where a genuine load-from-disk round trip is supported.
				IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
				FString UniquePackageName;
				FString UniqueAssetName;
				AssetTools.CreateUniqueAssetName(TEXT("/Game/UE387884StaleGuidGraph"), TEXT(""), UniquePackageName, UniqueAssetName);

				UPackage* Package = CreatePackage(*UniquePackageName);
				ASSERT_THAT(IsNotNull(Package));

				UFactory* Factory = NewObject<UUAFAnimGraphFactory>(GetTransientPackage());
				AnimNextAnimationGraph = CastChecked<UUAFAnimGraph>(Factory->FactoryCreateNew(
					UUAFAnimGraph::StaticClass(), Package, FName(*UniqueAssetName), RF_Public | RF_Standalone, nullptr, GWarn));
				ASSERT_THAT(IsNotNull(AnimNextAnimationGraph));

				URigVMLibraryNode* FuncNode = UAFTestsUtilities::AddFunctionNode(AnimNextAnimationGraph, TEXT("GetBool"));
				ASSERT_THAT(IsNotNull(FuncNode));
				UAFTestsUtilities::AddPin(AnimNextAnimationGraph, FuncNode, ERigVMPinDirection::Output,
					TEXT("ReturnValue"), TEXT("bool"), NAME_None, TEXT("true"));
				UUAFTestBlueprintLibrary::MarkFunctionAsPublic(AnimNextAnimationGraph, TEXT("GetBool"));
				UUAFTestBlueprintLibrary::RecompileVM(AnimNextAnimationGraph);

				const FAnimNextFunctionReference NameReference = FAnimNextFunctionReference::FromEventName(
					UE::UAF::UncookedOnly::FUtils::MakeFunctionWrapperEventFName(TEXT("GetBool")), AnimNextAnimationGraph);
				FunctionHeader = UE::UAF::UncookedOnly::FUtils::ResolveFunctionHeader(NameReference);
				ASSERT_THAT(IsTrue(FunctionHeader.IsValid()));
				ASSERT_THAT(IsTrue(FunctionHeader.Variant.Guid.IsValid()));
				ASSERT_THAT(IsTrue(FunctionHeader.Variant.Guid != FunctionHeader.LibraryPointer.GetGuid()));
			})
			.Then(TEXT("Create a Trait Stack node"), [&]()
			{
				CreateTraitStackNode();
			})
			.Then(TEXT("Add test trait with FBindableBool"), [&]()
			{
				const FString SharedDataPath = FUAFTestBindableTraitSharedData::StaticStruct()->GetPathName();
				const FString Properties = FString::Printf(
					TEXT("(DecoratorSharedDataStruct=\"/Script/CoreUObject.ScriptStruct'%s'\",Name=\"%s\")"),
					*SharedDataPath, *TestTraitName);

				const FName TraitName = Controller->AddTrait(
					FName(*TraitStackNodeName),
					FName(TEXT("/Script/AnimNextAnimGraph.RigDecorator_AnimNextCppDecorator")),
					FName(*TestTraitName),
					Properties);
				ASSERT_THAT(IsTrue(TraitName.ToString().Equals(TestTraitName)));
			})
			.Then(TEXT("Write a stale variant-Guid function binding into the pin default"), [&]()
			{
				URigVMPin* BoolPin = FindTestTraitBoolPin();
				ASSERT_THAT(IsNotNull(BoolPin));

				// Recreate what FromHeader produced before the fix: a reference carrying the variant Guid.
				// The function lives on this same asset so the reference survives the package round-trip.
				FRigVMGraphFunctionHeader StaleHeader = FunctionHeader;
				StaleHeader.LibraryPointer = FRigVMGraphFunctionIdentifier(FSoftObjectPath(), FString(), FunctionHeader.Variant.Guid);

				FUAFPropertyBinding Binding;
				Binding.SourceType = EUAFBindingSourceType::Function;
				Binding.SourceFunction = FAnimNextFunctionReference::FromHeader(StaleHeader, AnimNextAnimationGraph);

				FBindableBool Bound(true);
				Bound.SetBinding(MoveTemp(Binding));

				FString BoundText;
				FBindableBool::StaticStruct()->ExportText(BoundText, &Bound, nullptr, nullptr, 0, nullptr, true);
				ASSERT_THAT(IsTrue(Controller->SetPinDefaultValue(BoolPin->GetPinPath(), BoundText)));
				ASSERT_THAT(IsTrue(BoolPin->GetDefaultValue().Contains(FunctionHeader.Variant.Guid.ToString())));
			})
			.Then(TEXT("Save the package and purge it from memory"), [&]()
			{
				UPackage* Package = AnimNextAnimationGraph->GetPackage();
				ASSERT_THAT(IsNotNull(Package));
				SavedPackageName = Package->GetName();
				SavedAssetName = AnimNextAnimationGraph->GetName();
				SavedPackageFileName = FPackageName::LongPackageNameToFilename(SavedPackageName, FPackageName::GetAssetPackageExtension());

				Package->MarkAsFullyLoaded();
				FSavePackageArgs SaveArgs;
				SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
				SaveArgs.Error = GWarn;
				ASSERT_THAT(IsTrue(UPackage::SavePackage(Package, AnimNextAnimationGraph, *SavedPackageFileName, SaveArgs)));
				ASSERT_THAT(IsTrue(FPackageName::DoesPackageExist(SavedPackageName)));

				// Purge the package so the reload below deserializes from disk (same pattern as the
				// engine's FLoadingTestsScope): drop standalone flags, our references, then collect.
				ForEachObjectWithPackage(Package, [](UObject* InObject)
				{
					InObject->ClearFlags(RF_Standalone);
					return true;
				});
				Package->ClearFlags(RF_Standalone);
				AnimNextAnimationGraph = nullptr;
				Controller = nullptr;
				ControllerGraph = nullptr;

				// The graph edits above recorded undo transactions that hold hard references
				GEditor->ResetTransaction(FText::FromString(TEXT("UE387884 reload test")));

				CollectGarbage(RF_NoFlags);

				UPackage* LeftoverPackage = FindPackage(nullptr, *SavedPackageName);
				if (LeftoverPackage != nullptr)
				{
					FReferenceChainSearch::FindAndPrintStaleReferencesToObject(LeftoverPackage, EPrintStaleReferencesOptions::Display);
				}
				ASSERT_THAT(IsTrue(LeftoverPackage == nullptr));
			})
			.Then(TEXT("Reload from disk"), [&]()
			{
				ReloadedPackage = LoadPackage(nullptr, *SavedPackageName, LOAD_None);
				ASSERT_THAT(IsNotNull(ReloadedPackage));
			})
			// LoadPackage can return before deferred completion, so wait for the asset to be fully
			// loaded before inspecting it.
			.Until(TEXT("Wait for the reloaded asset to finish loading"), [&]()
			{
				const UUAFAnimGraph* ReloadedGraph = FindReloadedGraph();
				return ReloadedGraph != nullptr && !ReloadedGraph->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
			})
			.Then(TEXT("Verify the load path re-stamped the pin default"), [&]()
			{
				UUAFAnimGraph* ReloadedGraph = FindReloadedGraph();
				ASSERT_THAT(IsNotNull(ReloadedGraph));

				URigVMNode* StackNode = nullptr;
				for (URigVMGraph* Model : UUAFTestBlueprintLibrary::GetAllModels(ReloadedGraph))
				{
					StackNode = Model->FindNodeByName(FName(*TraitStackNodeName));
					if (StackNode != nullptr)
					{
						break;
					}
				}
				if (StackNode == nullptr)
				{
					ASSERT_FAIL("Trait stack node not found in the reloaded graph");
				}

				const FString BoolPinPath = FString::Printf(TEXT("%s.%s"), *TestTraitName, *BoolPinName);
				URigVMPin* BoolPin = StackNode->FindPin(BoolPinPath);
				ASSERT_THAT(IsNotNull(BoolPin));

				const FString FixedText = BoolPin->GetDefaultValue();
				ASSERT_THAT(IsTrue(FixedText.Contains(FunctionHeader.LibraryPointer.GetGuid().ToString())));
				ASSERT_THAT(IsFalse(FixedText.Contains(FunctionHeader.Variant.Guid.ToString())));
			});
	}

protected:
	UUAFSystem* FunctionAsset = nullptr;
	FRigVMGraphFunctionHeader FunctionHeader;
	FString SavedPackageName;
	FString SavedAssetName;
	FString SavedPackageFileName;
	UPackage* ReloadedPackage = nullptr;

	// Freshly loading objects can be hidden from FindObject until deferred completion runs, so
	// locate the reloaded asset through its package association instead.
	UUAFAnimGraph* FindReloadedGraph()
	{
		if (ReloadedPackage == nullptr)
		{
			return nullptr;
		}
		UUAFAnimGraph* FoundGraph = nullptr;
		ForEachObjectWithPackage(ReloadedPackage, [&FoundGraph](UObject* InObject)
		{
			FoundGraph = Cast<UUAFAnimGraph>(InObject);
			return FoundGraph == nullptr;
		});
		return FoundGraph;
	}

	URigVMPin* FindTestTraitBoolPin()
	{
		URigVMNode* StackNode = ControllerGraph->FindNodeByName(FName(*TraitStackNodeName));
		if (StackNode == nullptr)
		{
			return nullptr;
		}
		const FString BoolPinPath = FString::Printf(TEXT("%s.%s"), *TestTraitName, *BoolPinName);
		return StackNode->FindPin(BoolPinPath);
	}

	void CreateAnimNextAnimationGraph()
	{
		const TSubclassOf<UUAFAnimGraphFactory> AnimGraphFactoryClass = UUAFAnimGraphFactory::StaticClass();
		UObject* FactoryObject = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFAnimGraphFactory>(GetTransientPackage(), AnimGraphFactoryClass.Get()), UUAFAnimGraph::StaticClass(), "TestBindableTraitPinGraph");
		AnimNextAnimationGraph = CastChecked<UUAFAnimGraph>(FactoryObject);
		ASSERT_THAT(IsNotNull(AnimNextAnimationGraph));
		ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAnimationGraph)));
	}

	void CreateTraitStackNode()
	{
		Controller = UUAFTestBlueprintLibrary::GetControllerByName(AnimNextAnimationGraph, TEXT("RigVMGraph"));
		ASSERT_THAT(IsNotNull(Controller));

		ControllerGraph = Controller->GetGraph();
		ASSERT_THAT(IsNotNull(ControllerGraph));

		TestRunner->AddExpectedError(TEXT("Base Trait Data is Invalid. Please, select a new Base Trait."), EAutomationExpectedErrorFlags::Contains, -1);

		URigVMUnitNode* TraitStackNode = Controller->AddUnitNodeFromStructPath(
			FRigUnit_AnimNextTraitStack::StaticStruct()->GetPathName(),
			TEXT("Execute"),
			FVector2D::ZeroVector,
			TEXT("AnimNextTraitStack"));
		ASSERT_THAT(IsNotNull(TraitStackNode));
		ASSERT_THAT(IsNotNull(ControllerGraph->FindNodeByName(FName(*TraitStackNodeName))));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
