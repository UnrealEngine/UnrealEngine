// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER
#include "Bindings/MVVMConversionFunctionHelper.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Framework/MVVMConversionFunctionLibrary.h"
#include "K2Node_LoadAsset.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/ScopeExit.h"
#include "Styling/SlateBrush.h"
#include "MVVMBindingHelperTest.h"
#include "MVVMConversionFunctionPinFieldFilterTest.h"
#include "MVVMDeveloperProjectSettings.h"
#include "WidgetBlueprint.h"

// UE-347237: FCollection::GetFunctions filtered the argument pins of K2 node conversion functions with an inverted check:
// it kept a node when one of its input pins was NOT compatible with the source, instead of when one was.
// So a node with a single input was a candidate for every source it refuses, and not for the sources it accepts.
// K2Node_LoadAsset shows both sides: its single "Asset" input is a soft object pin,
// which accepts a soft texture and refuses an int32.
// The field list re-filters candidates by pin, so this was not the cause of the field list symptom reported in the ticket:
// see MVVMConversionFunctionPinFieldFilterTest for that one.
// FCollection only holds the K2 nodes listed in AllowedClassForConversionFunctions,
// and the editor only uses it with ConversionFunctionFilter=AllowedList (eg. FortniteGame/Config/DefaultModelViewViewModel.ini).
// The test is skipped with the engine default (BlueprintActionRegistry), and when LoadAsset is not listed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMConversionFunctionLibraryNodeFilterTest,
		"System.Plugins.MVVM.ConversionFunctionLibraryNodeFilter",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMVVMConversionFunctionLibraryNodeFilterTest::RunTest(const FString& Parameters)
{
	const FProperty* IntArgumentType = UMVVMViewModelBindingHelperTest::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMViewModelBindingHelperTest, PropertyB));
	UTEST_NOT_NULL("PropertyB is reflected", IntArgumentType);

	// CreateBlueprint checks that the name is free and makes the blueprint standalone: a unique name and the cleanup let the test run more than once per session.
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
		UUserWidget::StaticClass(),
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UWidgetBlueprint::StaticClass(), TEXT("MVVMConversionFunctionLibraryNodeFilterTest_Widget")),
		EBlueprintType::BPTYPE_Normal,
		UWidgetBlueprint::StaticClass(),
		UWidgetBlueprintGeneratedClass::StaticClass());
	UWidgetBlueprint* WidgetBlueprint = CastChecked<UWidgetBlueprint>(Blueprint);
	ON_SCOPE_EXIT
	{
		WidgetBlueprint->ClearFlags(RF_Public | RF_Standalone);
	};
	UTEST_NOT_NULL("WidgetBlueprint has a skeleton class", WidgetBlueprint->SkeletonGeneratedClass.Get());

	// Sanity-check the premise directly: LoadAsset's "Asset" input pin is a concrete soft-object pin, not
	// compatible with a plain int32 source. If this ever changes, the test below stops meaning anything.
	FEdGraphPinType IntPinType;
	GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(IntArgumentType, IntPinType);
	UK2Node_LoadAsset* TempNode = NewObject<UK2Node_LoadAsset>(GetTransientPackage());
	TempNode->AllocateDefaultPins();
	TArray<UEdGraphPin*> LoadAssetInputPins = UE::MVVM::ConversionFunctionHelper::FindInputPins(TempNode);
	UTEST_EQUAL("K2Node_LoadAsset has a single input pin", LoadAssetInputPins.Num(), 1);
	const bool bIgnoreArray = true;
	const bool bPinTypesCompatible = GetDefault<UEdGraphSchema_K2>()->ArePinTypesCompatible(IntPinType, LoadAssetInputPins[0]->PinType, WidgetBlueprint->SkeletonGeneratedClass.Get(), bIgnoreArray);
	UTEST_FALSE("LoadAsset's Asset pin is genuinely incompatible with an int32 source", bPinTypesCompatible);

	// Exact class match only: MVVM soft resource loading nodes (eg. UMVVMK2Node_LoadSoftTexture) subclass UK2Node_LoadAsset,
	// are separate candidates with their own pins, and IsChildOf would match them too.
	auto ContainsLoadAssetNode = [](const TArray<UE::MVVM::FConversionFunctionValue>& Functions)
	{
		return Functions.ContainsByPredicate([](const UE::MVVM::FConversionFunctionValue& Function)
			{
				return Function.IsNode() && Function.GetNode() == UK2Node_LoadAsset::StaticClass();
			});
	};

	// FCollection is only built in that mode: with BlueprintActionRegistry, the function permission check asserts on library functions, which have no Blueprint.
	if (GetDefault<UMVVMDeveloperProjectSettings>()->GetConversionFunctionFilter() != EMVVMDeveloperConversionFunctionFilterType::AllowedList)
	{
		AddInfo(TEXT("Skipped: ConversionFunctionFilter is not AllowedList in this project."));
		Blueprint->MarkAsGarbage();
		return true;
	}

	UE::MVVM::ConversionFunctionLibrary::FCollection Collection;

	// Without an argument or a return type the list is not filtered: LoadAsset is in it only when the project lists it.
	if (!ContainsLoadAssetNode(Collection.GetFunctions(WidgetBlueprint)))
	{
		AddInfo(TEXT("Skipped: K2Node_LoadAsset is not in AllowedClassForConversionFunctions in this project."));
		Blueprint->MarkAsGarbage();
		return true;
	}

	// Positive control: with the inverted check, LoadAsset was not a candidate for a source its Asset pin accepts.
	const FProperty* SoftTextureArgumentType = UMVVMConversionFunctionPinFieldFilterTestViewModel::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMConversionFunctionPinFieldFilterTestViewModel, SoftTextureValue));
	UTEST_NOT_NULL("SoftTextureValue is reflected", SoftTextureArgumentType);
	UTEST_TRUE("LoadAsset is a conversion function candidate for a soft texture source", ContainsLoadAssetNode(Collection.GetFunctions(WidgetBlueprint, SoftTextureArgumentType, nullptr)));

	UTEST_FALSE("LoadAsset is not a conversion function candidate for an incompatible int32 source", ContainsLoadAssetNode(Collection.GetFunctions(WidgetBlueprint, IntArgumentType, nullptr)));

	// The LoadAsset output is a UObject: it can feed a UObject destination, not a texture.
	const FProperty* ObjectReturnType = FSlateBrush::StaticStruct()->FindPropertyByName(TEXT("ResourceObject"));
	const FProperty* TextureReturnType = UMVVMConversionFunctionPinFieldFilterTestViewModel::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMConversionFunctionPinFieldFilterTestViewModel, TextureValue));
	UTEST_NOT_NULL("FSlateBrush::ResourceObject is reflected", ObjectReturnType);
	UTEST_NOT_NULL("TextureValue is reflected", TextureReturnType);
	TestTrue(TEXT("LoadAsset is a candidate for a soft texture source and a UObject destination"), ContainsLoadAssetNode(Collection.GetFunctions(WidgetBlueprint, SoftTextureArgumentType, ObjectReturnType)));
	TestFalse(TEXT("LoadAsset is not a candidate for a texture destination"), ContainsLoadAssetNode(Collection.GetFunctions(WidgetBlueprint, SoftTextureArgumentType, TextureReturnType)));

	Blueprint->MarkAsGarbage();

	return true;
}

#endif //WITH_AUTOMATION_WORKER
