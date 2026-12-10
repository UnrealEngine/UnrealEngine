// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bindings/MVVMConversionFunctionHelper.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/Image.h"
#include "EdGraphSchema_K2.h"
#include "HAL/FileManager.h"
#include "K2Node.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "MVVMBlueprintViewCondition.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMDeveloperProjectSettings.h"
#include "Tests/MVVMTestBlueprintFixture.h"
#include "UObject/MetaData.h"
#include "UObject/SavePackage.h"
#include "WidgetBlueprintFactory.h"

#if WITH_AUTOMATION_WORKER && WITH_METADATA

namespace UE::MVVM::Private::WrapperGraphMetaDataTest
{

static const FName FloatFieldName = TEXT("V_FieldB");
static const FName MaterialFieldName = TEXT("V_Mat");
/** A function without arguments that the UEFN MVVM permissions allow as an event or condition destination. */
static const TCHAR* StopAnimationsFunctionName = TEXT("QueueStopAllAnimations");
constexpr int32 NumPasses = 10;

/** The edits a pass makes before it compiles the widget. */
enum class EPassEdit : uint8
{
	None = 0,
	EditFloatField = 1 << 0,
	RecreateGeneratedGraphs = 1 << 1,
	RebindMaterialField = 1 << 2,
	RenameViewModel = 1 << 3,
};
ENUM_CLASS_FLAGS(EPassEdit);

/**
 * A Widget Blueprint shaped like a UEFN widget with Verse fields: FieldNotify variables of the widget itself,
 * a float one bound two-way to an image opacity and a soft material one bound to an image brush through the automatic conversion.
 */
struct FVerseFieldWidgetFixture
{
	~FVerseFieldWidgetFixture()
	{
		if (WidgetBlueprint)
		{
			WidgetBlueprint->ClearFlags(RF_Public | RF_Standalone);
		}
		if (Package)
		{
			Package->SetDirtyFlag(false);
		}
		if (!SavedFilename.IsEmpty())
		{
			IFileManager::Get().Delete(*SavedFilename);
		}
	}

	bool TryInitialize(FAutomationTestBase& Test, const TCHAR* FixtureName)
	{
		EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
		if (!Test.TestNotNull(TEXT("The MVVM editor subsystem is available"), EditorSubsystem))
		{
			return false;
		}

		// Package metadata is keyed by object path, so the widget needs a package of its own; it is saved, so it is not transient.
		Package = CreatePackage(*FString::Printf(TEXT("/Temp/%s_%s"), FixtureName, *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
		Factory->ParentClass = UUserWidget::StaticClass();
		WidgetBlueprint = Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(
			UWidgetBlueprint::StaticClass(), Package, FixtureName, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
		if (!Test.TestNotNull(TEXT("The Widget Blueprint was created"), WidgetBlueprint))
		{
			return false;
		}

		UCanvasPanel* Canvas = WidgetBlueprint->WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Canvas"));
		WidgetBlueprint->WidgetTree->RootWidget = Canvas;
		BrushImage = WidgetBlueprint->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Img_A"));
		OpacityImage = WidgetBlueprint->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Img_B"));
		for (UImage* Image : { BrushImage, OpacityImage })
		{
			Image->bIsVariable = true;
			Canvas->AddChild(Image);
		}

		FEdGraphPinType FloatPinType;
		FloatPinType.PinCategory = UEdGraphSchema_K2::PC_Real;
		FloatPinType.PinSubCategory = UEdGraphSchema_K2::PC_Double;
		FEdGraphPinType MaterialPinType;
		MaterialPinType.PinCategory = UEdGraphSchema_K2::PC_SoftObject;
		MaterialPinType.PinSubCategoryObject = UMaterialInterface::StaticClass();
		for (const TPair<FName, FEdGraphPinType>& Field : { TPair<FName, FEdGraphPinType>(FloatFieldName, FloatPinType),
			TPair<FName, FEdGraphPinType>(MaterialFieldName, MaterialPinType) })
		{
			if (!Test.TestTrue(FString::Printf(TEXT("The field %s was added"), *Field.Key.ToString()),
				FBlueprintEditorUtils::AddMemberVariable(WidgetBlueprint, Field.Key, Field.Value)))
			{
				return false;
			}
			FBlueprintEditorUtils::SetBlueprintVariableMetaData(WidgetBlueprint, Field.Key, nullptr, FBlueprintMetadata::MD_FieldNotify, TEXT(""));
		}

		if (!Test.TestNotNull(TEXT("The Widget Blueprint has an MVVM view"), EditorSubsystem->RequestView(WidgetBlueprint))
			|| !TryCompile(Test, EBlueprintCompileOptions::None))
		{
			return false;
		}

		FMVVMBlueprintViewBinding& OpacityBinding = EditorSubsystem->AddBinding(WidgetBlueprint);
		FString PathError;
		EditorSubsystem->SetSourcePathForBinding(WidgetBlueprint, OpacityBinding,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, FloatFieldName.ToString(), PathError));
		EditorSubsystem->SetDestinationPathForBinding(WidgetBlueprint, OpacityBinding,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, OpacityImage, TEXT("RenderOpacity"), PathError), false);
		EditorSubsystem->SetBindingTypeForBinding(WidgetBlueprint, OpacityBinding, EMVVMBindingMode::TwoWay);
		if (!Test.TestTrue(TEXT("The opacity binding paths resolve: ") + PathError, PathError.IsEmpty()))
		{
			return false;
		}
		return TryAddMaterialBinding(Test) && TryCompile(Test, EBlueprintCompileOptions::None);
	}

	bool TryAddMaterialBinding(FAutomationTestBase& Test)
	{
		FMVVMBlueprintViewBinding& Binding = EditorSubsystem->AddBinding(WidgetBlueprint);
		MaterialBindingId = Binding.BindingId;
		FString PathError;
		EditorSubsystem->SetSourcePathForBinding(WidgetBlueprint, Binding,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, MaterialFieldName.ToString(), PathError));
		EditorSubsystem->SetDestinationPathForBinding(WidgetBlueprint, Binding,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, BrushImage, TEXT("Brush"), PathError), false);
		if (!Test.TestTrue(TEXT("The brush binding paths resolve: ") + PathError, PathError.IsEmpty())
			|| !Test.TestTrue(TEXT("A conversion is found for the brush binding"),
				EditorSubsystem->TryAutoConvertBinding(WidgetBlueprint, Binding, NAME_None)))
		{
			return false;
		}

		const UMVVMBlueprintViewConversionFunction* Conversion = Binding.Conversion.GetConversionFunction(true);
		const UClass* ConversionNode = Conversion ? Conversion->GetConversionFunction().GetNode().Get() : nullptr;
		return Test.TestEqual(TEXT("The brush binding converts with the asynchronous soft material node"),
			ConversionNode ? ConversionNode->GetName() : FString(), FString(TEXT("MVVMK2Node_MakeBrushFromSoftMaterial")));
	}

	/** A ViewModel with a generated setter, an event and a condition: each one compiles to generated graphs of its own. */
	bool TryAddViewModelEventAndCondition(FAutomationTestBase& Test)
	{
		const FGuid ViewModelId = EditorSubsystem->AddViewModel(WidgetBlueprint, UMVVMViewBlueprintPreCompileTestViewModel::StaticClass());
		FMVVMBlueprintViewModelContext* ViewModelContext = EditorSubsystem->GetView(WidgetBlueprint)->FindViewModel(ViewModelId);
		if (!Test.TestNotNull(TEXT("The ViewModel was added"), ViewModelContext))
		{
			return false;
		}
		ViewModelContext->CreationType = EMVVMBlueprintViewModelContextCreationType::Manual;
		ViewModelName = ViewModelContext->GetViewModelName();

		FString PathError;
		UMVVMBlueprintViewEvent* Event = EditorSubsystem->AddEvent(WidgetBlueprint);
		if (!Test.TestNotNull(TEXT("The event was added"), Event))
		{
			return false;
		}
		EditorSubsystem->SetEventPath(Event,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, TEXT("OnVisibilityChanged"), PathError), false);
		EditorSubsystem->SetEventDestinationPath(Event,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, StopAnimationsFunctionName, PathError));

		UMVVMBlueprintViewCondition* Condition = EditorSubsystem->AddCondition(WidgetBlueprint);
		if (!Test.TestNotNull(TEXT("The condition was added"), Condition))
		{
			return false;
		}
		EditorSubsystem->SetConditionPath(Condition,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, FloatFieldName.ToString(), PathError), false);
		EditorSubsystem->SetConditionDestinationPath(Condition,
			EditorSubsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, StopAnimationsFunctionName, PathError));

		return Test.TestTrue(TEXT("The event and condition paths resolve: ") + PathError, PathError.IsEmpty())
			&& Test.TestNotNull(TEXT("The event has a wrapper graph"), Event->GetOrCreateWrapperGraph())
			&& Test.TestNotNull(TEXT("The condition has a wrapper graph"), Condition->GetOrCreateWrapperGraph())
			&& TryCompile(Test, EBlueprintCompileOptions::None);
	}

	bool TryEdit(FAutomationTestBase& Test, EPassEdit Edit, int32 PassIndex)
	{
		if (EnumHasAnyFlags(Edit, EPassEdit::RenameViewModel))
		{
			const FName NewViewModelName(*FString::Printf(TEXT("RenamedViewModel_%d"), PassIndex));
			FText RenameError;
			if (!Test.TestTrue(FString::Printf(TEXT("The ViewModel was renamed to %s"), *NewViewModelName.ToString()),
				EditorSubsystem->RenameViewModel(WidgetBlueprint, ViewModelName, NewViewModelName, RenameError)))
			{
				return false;
			}
			ViewModelName = NewViewModelName;
		}
		if (EnumHasAnyFlags(Edit, EPassEdit::EditFloatField))
		{
			FBPVariableDescription* Field = WidgetBlueprint->NewVariables.FindByPredicate(
				[](const FBPVariableDescription& Variable) { return Variable.VarName == FloatFieldName; });
			if (!Test.TestNotNull(TEXT("The float field exists"), Field))
			{
				return false;
			}
			Field->DefaultValue = FString::SanitizeFloat(1.0 / (PassIndex + 2));
			FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);
		}
		if (EnumHasAnyFlags(Edit, EPassEdit::RecreateGeneratedGraphs))
		{
			EditorSubsystem->GetView(WidgetBlueprint)->RecreateGeneratedGraphs();
		}
		if (EnumHasAnyFlags(Edit, EPassEdit::RebindMaterialField))
		{
			const FMVVMBlueprintViewBinding* Binding = EditorSubsystem->GetView(WidgetBlueprint)->GetBinding(MaterialBindingId);
			if (!Test.TestNotNull(TEXT("The brush binding exists"), Binding))
			{
				return false;
			}
			EditorSubsystem->RemoveBinding(WidgetBlueprint, *Binding);
			return TryAddMaterialBinding(Test);
		}
		return true;
	}

	bool TryCompile(FAutomationTestBase& Test, EBlueprintCompileOptions Options)
	{
		FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, Options);
		return Test.TestFalse(TEXT("The Widget Blueprint compiled without errors"), WidgetBlueprint->Status == BS_Error);
	}

	/** Saves the package and returns the size of the file, or INDEX_NONE when the save failed. */
	int64 SaveAndGetFileSize(FAutomationTestBase& Test)
	{
		SavedFilename = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MVVMWrapperGraphMetaDataTest"),
			FPackageName::GetShortName(Package) + FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		if (!Test.TestTrue(TEXT("The widget package was saved"), UPackage::SavePackage(Package, nullptr, *SavedFilename, SaveArgs)))
		{
			return INDEX_NONE;
		}
		return IFileManager::Get().FileSize(*SavedFilename);
	}


	UPackage* Package = nullptr;
	UWidgetBlueprint* WidgetBlueprint = nullptr;
	UMVVMEditorSubsystem* EditorSubsystem = nullptr;
	UImage* BrushImage = nullptr;
	UImage* OpacityImage = nullptr;
	FGuid MaterialBindingId;
	FName ViewModelName;
	FString SavedFilename;
};

/**
 * Runs NumPasses passes of Edit and a compile without garbage collection, as the Verse field tools do, saving after each one when bSave is set.
 * The package metadata entry count (and file size) must not grow past the first pass, and no entry may be orphaned.
 */
bool TryRunPasses(FAutomationTestBase& Test, const TCHAR* FixtureName, EPassEdit Edit, bool bSave, bool bWithViewModelEventAndCondition = false)
{
	FVerseFieldWidgetFixture Fixture;
	if (!Fixture.TryInitialize(Test, FixtureName)
		|| (bWithViewModelEventAndCondition && !Fixture.TryAddViewModelEventAndCondition(Test)))
	{
		return false;
	}

	int32 FirstMetaDataCount = INDEX_NONE;
	int64 FirstFileSize = INDEX_NONE;
	for (int32 PassIndex = 0; PassIndex < NumPasses; ++PassIndex)
	{
		if (!Fixture.TryEdit(Test, Edit, PassIndex) || !Fixture.TryCompile(Test, EBlueprintCompileOptions::SkipGarbageCollection))
		{
			return false;
		}

		const int64 FileSize = bSave ? Fixture.SaveAndGetFileSize(Test) : INDEX_NONE;
		const TArray<FSoftObjectPath> OrphanedKeys = FindOrphanedMetaDataKeys(Fixture.Package);
		const int32 MetaDataCount = Fixture.Package->GetMetaData().ObjectMetaDataMap.Num();
		Test.AddInfo(FString::Printf(TEXT("Pass %d: %d metadata entries, %d orphaned entries, file size %lld"),
			PassIndex, MetaDataCount, OrphanedKeys.Num(), FileSize));
		for (const FSoftObjectPath& OrphanedKey : OrphanedKeys)
		{
			Test.AddInfo(FString::Printf(TEXT("  orphaned metadata key: %s"), *OrphanedKey.ToString()));
		}

		if (PassIndex == 0)
		{
			FirstMetaDataCount = MetaDataCount;
			FirstFileSize = FileSize;
		}
		else
		{
			Test.TestEqual(FString::Printf(TEXT("Pass %d keeps the package metadata entry count"), PassIndex), MetaDataCount, FirstMetaDataCount);
			if (bSave)
			{
				// Generated names change between passes; a leaked entry costs more than 100 bytes.
				Test.TestTrue(FString::Printf(TEXT("Pass %d keeps the saved file size (%lld, first pass %lld)"), PassIndex, FileSize, FirstFileSize),
					FileSize <= FirstFileSize + 64);
			}
		}
		Test.TestEqual(FString::Printf(TEXT("Pass %d leaves no metadata for objects that no longer exist"), PassIndex), OrphanedKeys.Num(), 0);

		// The wrapper graph finds its conversion node through the node's metadata entry, so the cleanup must keep live entries.
		const FMVVMBlueprintViewBinding* Binding = Fixture.EditorSubsystem->GetView(Fixture.WidgetBlueprint)->GetBinding(Fixture.MaterialBindingId);
		const UMVVMBlueprintViewConversionFunction* Conversion = Binding ? Binding->Conversion.GetConversionFunction(true) : nullptr;
		const UK2Node* ConversionNode =
			Conversion ? UE::MVVM::ConversionFunctionHelper::GetWrapperNode(Conversion->GetWrapperGraph()) : nullptr;
		Test.TestTrue(FString::Printf(TEXT("Pass %d: the brush conversion graph still finds its conversion node"), PassIndex),
			ConversionNode && ConversionNode->GetClass()->GetName() == TEXT("MVVMK2Node_MakeBrushFromSoftMaterial"));
	}
	return true;
}

} // namespace UE::MVVM::Private::WrapperGraphMetaDataTest


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMWrapperGraphMetaDataFieldEditTest,
	"System.Plugins.MVVM.Compiler.WrapperGraphMetaData.FieldEditDoesNotGrow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FMVVMWrapperGraphMetaDataFieldEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::WrapperGraphMetaDataTest;
	return TryRunPasses(*this, TEXT("WBP_WrapperGraphFieldEdit"), EPassEdit::EditFloatField, false);
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMWrapperGraphMetaDataRecreateTest,
	"System.Plugins.MVVM.Compiler.WrapperGraphMetaData.RecreateGeneratedGraphsDoesNotGrow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FMVVMWrapperGraphMetaDataRecreateTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::WrapperGraphMetaDataTest;
	return TryRunPasses(*this, TEXT("WBP_WrapperGraphRecreate"), EPassEdit::RecreateGeneratedGraphs, false);
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMWrapperGraphMetaDataRebindTest,
	"System.Plugins.MVVM.Compiler.WrapperGraphMetaData.RebindDoesNotGrow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FMVVMWrapperGraphMetaDataRebindTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::WrapperGraphMetaDataTest;
	return TryRunPasses(*this, TEXT("WBP_WrapperGraphRebind"), EPassEdit::RebindMaterialField, false);
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMWrapperGraphMetaDataSavedSizeTest,
	"System.Plugins.MVVM.Compiler.WrapperGraphMetaData.SavedFileDoesNotGrow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FMVVMWrapperGraphMetaDataSavedSizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::WrapperGraphMetaDataTest;
	return TryRunPasses(*this, TEXT("WBP_WrapperGraphSavedSize"),
		EPassEdit::EditFloatField | EPassEdit::RecreateGeneratedGraphs | EPassEdit::RebindMaterialField, true);
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMWrapperGraphMetaDataViewModelEventConditionTest,
	"System.Plugins.MVVM.Compiler.WrapperGraphMetaData.ViewModelEventConditionDoNotGrow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FMVVMWrapperGraphMetaDataViewModelEventConditionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::WrapperGraphMetaDataTest;
	// Events and conditions can be disabled in the project settings.
	UMVVMDeveloperProjectSettings* Settings = GetMutableDefault<UMVVMDeveloperProjectSettings>();
	TGuardValue<bool> AllowBindingEvent(Settings->bAllowBindingEvent, true);
	TGuardValue<bool> AllowConditionBinding(Settings->bAllowConditionBinding, true);
	return TryRunPasses(*this, TEXT("WBP_WrapperGraphViewModel"), EPassEdit::RecreateGeneratedGraphs | EPassEdit::RenameViewModel, true, true);
}

#endif // WITH_AUTOMATION_WORKER && WITH_METADATA
