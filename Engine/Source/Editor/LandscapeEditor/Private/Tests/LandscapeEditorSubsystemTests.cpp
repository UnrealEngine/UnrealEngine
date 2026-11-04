// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "CQTest.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "EditorWorldUtils.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeEdMode.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "LandscapeEditorDetailCustomization_NewLandscape.h"
#include "LandscapeEditorObject.h"
#include "LandscapeEditorSubsystem.h"
#include "LandscapeInfo.h"
#include "LandscapeLayerInfoObject.h"
#include "LandscapeProxy.h"
#include "LandscapeSettings.h"
#include "LandscapeTiledImage.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionLandscapeLayerWeight.h"
#include "Math/Box.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include <limits>

// The tests call the experimental API directly.
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

TEST_CLASS_WITH_FLAGS(LandscapeEditorSubsystem, "Editor.Landscape.Scripting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FScopedEditorWorld> ScopedEditorWorld;
	ULandscapeEditorSubsystem* Subsystem = nullptr;
	ALandscape* Landscape = nullptr;

	/**
	 * Every function that takes a landscape, labelled with its compiler-checked name and bound to default arguments so the
	 * AllFunctions_ tests can call each one with any landscape. Each validates the landscape before reading any other
	 * argument, so the defaults only need to be well-formed.
	 */
	TArray<TPair<const TCHAR*, TFunction<void(ALandscape*)>>> GetAllLandscapeFunctionsWithDefaultParams() const
	{
		ULandscapeEditorSubsystem* S = Subsystem;
		const FName EditLayerName = TEXT("Layer");
		const FName PaintLayerName = TEXT("Grass");
		const FString FilePath = TestFilePath(TEXT("Default.png"));
		return {
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, CreateEditLayer), [S](ALandscape* L) { S->CreateEditLayer(L, TEXT("New"), nullptr, INDEX_NONE); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetEditLayerNames), [S](ALandscape* L) { S->GetEditLayerNames(L); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetEditLayerType), [S, EditLayerName](ALandscape* L) { S->GetEditLayerType(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetEditLayerIndex), [S, EditLayerName](ALandscape* L) { S->GetEditLayerIndex(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, RenameEditLayer), [S, EditLayerName](ALandscape* L) { S->RenameEditLayer(L, EditLayerName, TEXT("Renamed")); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, DeleteEditLayer), [S, EditLayerName](ALandscape* L) { S->DeleteEditLayer(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, MoveEditLayer), [S, EditLayerName](ALandscape* L) { S->MoveEditLayer(L, EditLayerName, 0); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, IsEditLayerVisible), [S, EditLayerName](ALandscape* L) { S->IsEditLayerVisible(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetEditLayerVisible), [S, EditLayerName](ALandscape* L) { S->SetEditLayerVisible(L, EditLayerName, false); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, IsEditLayerLocked), [S, EditLayerName](ALandscape* L) { S->IsEditLayerLocked(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetEditLayerLocked), [S, EditLayerName](ALandscape* L) { S->SetEditLayerLocked(L, EditLayerName, true); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SupportsEditLayerHeightmapAlpha), [S, EditLayerName](ALandscape* L) { S->SupportsEditLayerHeightmapAlpha(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetEditLayerHeightmapAlpha), [S, EditLayerName](ALandscape* L) { S->GetEditLayerHeightmapAlpha(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetEditLayerHeightmapAlpha), [S, EditLayerName](ALandscape* L) { S->SetEditLayerHeightmapAlpha(L, EditLayerName, 0.5f); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SupportsEditLayerWeightmapAlpha), [S, EditLayerName](ALandscape* L) { S->SupportsEditLayerWeightmapAlpha(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetEditLayerWeightmapAlpha), [S, EditLayerName](ALandscape* L) { S->GetEditLayerWeightmapAlpha(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetEditLayerWeightmapAlpha), [S, EditLayerName](ALandscape* L) { S->SetEditLayerWeightmapAlpha(L, EditLayerName, 0.5f); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetActiveEditLayer), [S, EditLayerName](ALandscape* L) { S->SetActiveEditLayer(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetActiveEditLayer), [S](ALandscape* L) { S->GetActiveEditLayer(L); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, DeleteLandscape), [S](ALandscape* L) { S->DeleteLandscape(L); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetLandscapeComponentCount), [S](ALandscape* L) { S->GetLandscapeComponentCount(L); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetLandscapeResolution), [S](ALandscape* L) { S->GetLandscapeResolution(L); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetTargetLayerNames), [S](ALandscape* L) { S->GetTargetLayerNames(L); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, AddTargetLayer), [S, PaintLayerName](ALandscape* L) { S->AddTargetLayer(L, PaintLayerName, nullptr); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, RemoveTargetLayer), [S, PaintLayerName](ALandscape* L) { S->RemoveTargetLayer(L, PaintLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetTargetLayerInfo), [S, PaintLayerName](ALandscape* L) { S->GetTargetLayerInfo(L, PaintLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetTargetLayerInfo), [S, PaintLayerName](ALandscape* L) { S->SetTargetLayerInfo(L, PaintLayerName, nullptr); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, ExportHeightmapToFile), [S, EditLayerName, FilePath](ALandscape* L) { S->ExportHeightmapToFile(L, EditLayerName, FilePath, true); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, ExportWeightmapToFile), [S, EditLayerName, PaintLayerName, FilePath](ALandscape* L) { S->ExportWeightmapToFile(L, EditLayerName, PaintLayerName, FilePath, true); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetHeightmapData), [S, EditLayerName](ALandscape* L) { S->GetHeightmapData(L, EditLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetHeightmapData), [S, EditLayerName](ALandscape* L) { S->SetHeightmapData(L, EditLayerName, TArray<double>()); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetWeightmapData), [S, EditLayerName, PaintLayerName](ALandscape* L) { S->GetWeightmapData(L, EditLayerName, PaintLayerName); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, SetWeightmapData), [S, EditLayerName, PaintLayerName](ALandscape* L) { S->SetWeightmapData(L, EditLayerName, PaintLayerName, TArray<float>()); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, ImportHeightmapFromFile), [S, EditLayerName, FilePath](ALandscape* L) { S->ImportHeightmapFromFile(L, EditLayerName, FilePath, false, false); } },
			{ GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, ImportWeightmapFromFile), [S, EditLayerName, PaintLayerName, FilePath](ALandscape* L) { S->ImportWeightmapFromFile(L, EditLayerName, PaintLayerName, FilePath, false, false); } },
		};
	}

	/** Every function that takes no landscape, for the reflection check. */
	static TArray<const TCHAR*> GetAllNonLandscapeFunctionNames()
	{
		return {
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetLandscapes),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, CreateLandscape),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, RetrieveTargetLayerNamesFromMaterial),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, CreateTargetLayerInfo),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetTargetLayerInfoDefaultFolder),
		};
	}

	/** Names of every function in GetAllLandscapeFunctionsWithDefaultParams(), for checks that don't call them. */
	TArray<const TCHAR*> GetAllLandscapeFunctionNames() const
	{
		TArray<const TCHAR*> FunctionNames;
		for (const TPair<const TCHAR*, TFunction<void(ALandscape*)>>& Function : GetAllLandscapeFunctionsWithDefaultParams())
		{
			FunctionNames.Add(Function.Key);
		}
		return FunctionNames;
	}

	BEFORE_EACH()
	{
		FWorldInitializationValues InitializationValues;
		InitializationValues.CreateWorldPartition(false);
		InitializationValues.EnableWorldPartitionStreaming(false);
		ScopedEditorWorld = FAutomationEditorCommonUtils::CreateScopedEditorWorld(TEXT("Basic"), InitializationValues);
		ASSERT_THAT(IsNotNull(ScopedEditorWorld.Get()));
		ASSERT_THAT(IsNotNull(ScopedEditorWorld->GetWorld()));

		Subsystem = GEditor->GetEditorSubsystem<ULandscapeEditorSubsystem>();
		ASSERT_THAT(IsNotNull(Subsystem));
		ASSERT_THAT(IsTrue(GetDefault<ULandscapeSettings>()->MaxNumberOfLayers >= 5,
			TEXT("These tests need Landscape project setting MaxNumberOfLayers >= 5.")));

		Landscape = CreateLandscape();
		ASSERT_THAT(IsNotNull(Landscape, TEXT("Failed to create the test landscape.")));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer") }), TEXT("A new landscape should have one edit layer named Layer.")));

		// Undo in these tests must never reach transactions from landscape creation or an earlier test.
		GEditor->ResetTransaction(INVTEXT("LandscapeEditorSubsystem test"));
	}

	AFTER_EACH()
	{
		ON_SCOPE_EXIT
		{
			Landscape = nullptr;
			ScopedEditorWorld.Reset();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(TestFilePath(TEXT("Default.png"))), /*RequireExists = */false, /*Tree = */true);
		};
		GEditor->ResetTransaction(INVTEXT("LandscapeEditorSubsystem test"));
		GLevelEditorModeTools().ActivateMode(FBuiltinEditorModes::EM_Default);
	}

	TEST_METHOD(GetLandscapes_ReturnsLandscapesInEditorWorld)
	{
		TArray<ALandscape*> Landscapes;
		ExpectNotRaised([this, &Landscapes] { Landscapes = Subsystem->GetLandscapes(); });
		ASSERT_THAT(IsTrue(Landscapes == TArray<ALandscape*>({ Landscape })));
	}

	TEST_METHOD(AllFunctions_AreReflectedForPython)
	{
		// The other tests call the C++ functions directly, so this is what notices a dropped UFUNCTION, a lost
		// PythonCallable tag or a renamed Landscape parameter (the Python keyword argument).
		const auto FindPythonCallable = [this](const TCHAR* FunctionName) -> const UFunction*
		{
			const UFunction* Function = ULandscapeEditorSubsystem::StaticClass()->FindFunctionByName(FunctionName);
			if (!Assert.IsNotNull(Function, FString::Printf(TEXT("%s is not a UFUNCTION."), FunctionName)))
			{
				return nullptr;
			}
			if (!Assert.IsTrue(Function->HasMetaData(TEXT("PythonCallable")), FString::Printf(TEXT("%s is not tagged PythonCallable."), FunctionName))
				|| !Assert.IsFalse(Function->HasAnyFunctionFlags(FUNC_BlueprintCallable),
					FString::Printf(TEXT("%s must not be BlueprintCallable."), FunctionName)))
			{
				return nullptr;
			}
			return Function;
		};

		for (const TCHAR* FunctionName : GetAllNonLandscapeFunctionNames())
		{
			FindPythonCallable(FunctionName);
		}

		for (const TCHAR* FunctionName : GetAllLandscapeFunctionNames())
		{
			if (const UFunction* Function = FindPythonCallable(FunctionName))
			{
				const FObjectProperty* LandscapeParam = CastField<FObjectProperty>(Function->FindPropertyByName(TEXT("Landscape")));
				if (LandscapeParam == nullptr || LandscapeParam->PropertyClass != ALandscape::StaticClass())
				{
					Assert.Fail(FString::Printf(TEXT("%s has no ALandscape* parameter named Landscape."), FunctionName));
				}
			}
		}
	}

	TEST_METHOD(AllFunctions_RaiseForNoneLandscape)
	{
		for (const TPair<const TCHAR*, TFunction<void(ALandscape*)>>& Function : GetAllLandscapeFunctionsWithDefaultParams())
		{
			const FString RaisedError = Capture([&Function] { Function.Value(nullptr); });
			if (!RaisedError.StartsWith(TEXT("landscape is None")))
			{
				Assert.Fail(FString::Printf(TEXT("%s: Python adds the class name, so the message itself must not carry a prefix. Got \"%s\"."),
					Function.Key, *RaisedError));
			}
		}
	}

	TEST_METHOD(AllFunctions_LogErrorWithoutScriptFrame)
	{
		// Without a script frame RaiseScriptError reports nothing, so a C++ caller gets the error in the log instead.
		const TArray<TPair<const TCHAR*, TFunction<void(ALandscape*)>>> Functions = GetAllLandscapeFunctionsWithDefaultParams();
		Assert.ExpectError(TEXT("LandscapeEditorSubsystem: landscape is None or has been destroyed."), Functions.Num());
		for (const TPair<const TCHAR*, TFunction<void(ALandscape*)>>& Function : Functions)
		{
			Function.Value(nullptr);
		}
	}

	TEST_METHOD(AllFunctions_RaiseForDestroyedLandscape)
	{
		ALandscape* DestroyedLandscape = Landscape;
		ASSERT_THAT(IsTrue(ScopedEditorWorld->GetWorld()->EditorDestroyActor(DestroyedLandscape, true)));
		Landscape = nullptr;

		for (const TPair<const TCHAR*, TFunction<void(ALandscape*)>>& Function : GetAllLandscapeFunctionsWithDefaultParams())
		{
			ExpectRaised([&Function, DestroyedLandscape] { Function.Value(DestroyedLandscape); },
				TEXT("landscape is None or has been destroyed"), Function.Key);
		}
	}

	TEST_METHOD(AllFunctions_RaiseForNonEditorWorld)
	{
		UWorld* PreviewWorld = UWorld::CreateWorld(EWorldType::EditorPreview, false);
		ASSERT_THAT(IsNotNull(PreviewWorld));
		ON_SCOPE_EXIT
		{
			PreviewWorld->DestroyWorld(false);
		};

		ALandscape* PreviewLandscape = PreviewWorld->SpawnActor<ALandscape>();
		ASSERT_THAT(IsNotNull(PreviewLandscape));

		for (const TPair<const TCHAR*, TFunction<void(ALandscape*)>>& Function : GetAllLandscapeFunctionsWithDefaultParams())
		{
			ExpectRaised([&Function, PreviewLandscape] { Function.Value(PreviewLandscape); }, TEXT("is not in the editor world"), Function.Key);
		}
	}

	TEST_METHOD(AllFunctions_RaiseForUninitializedLandscape)
	{
		ALandscape* EmptyLandscape = ScopedEditorWorld->GetWorld()->SpawnActor<ALandscape>();
		ASSERT_THAT(IsNotNull(EmptyLandscape));
		ASSERT_THAT(IsTrue(EmptyLandscape->GetEditLayersConst().IsEmpty()));

		for (const TPair<const TCHAR*, TFunction<void(ALandscape*)>>& Function : GetAllLandscapeFunctionsWithDefaultParams())
		{
			ExpectRaised([&Function, EmptyLandscape] { Function.Value(EmptyLandscape); }, TEXT("has no edit layers"), Function.Key);
		}
		ASSERT_THAT(IsTrue(EmptyLandscape->GetEditLayersConst().IsEmpty()));
	}

	TEST_METHOD(GetEditLayerNames_ReturnsNamesBottomToTop)
	{
		CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("Bottom"), nullptr, 0);

		TArray<FName> Names;
		ExpectNotRaised([this, &Names] { Names = Subsystem->GetEditLayerNames(Landscape); });
		ASSERT_THAT(IsTrue(Names == TArray<FName>({ TEXT("Bottom"), TEXT("Layer"), TEXT("Top") })));
	}

	TEST_METHOD(GetEditLayerType_ReturnsEditLayerClass)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ASSERT_THAT(IsTrue(GetEditLayerType(TEXT("Layer")) == ULandscapeEditLayer::StaticClass()));
		ASSERT_THAT(IsTrue(GetEditLayerType(TEXT("Splines")) == ULandscapeEditLayerSplines::StaticClass()));
	}

	TEST_METHOD(GetEditLayerType_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->GetEditLayerType(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(GetEditLayerIndex_ReturnsStackPosition)
	{
		CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("Bottom"), nullptr, 0);
		ASSERT_THAT(AreEqual(0, GetValue<int32>([this] { return Subsystem->GetEditLayerIndex(Landscape, TEXT("Bottom")); })));
		ASSERT_THAT(AreEqual(1, GetValue<int32>([this] { return Subsystem->GetEditLayerIndex(Landscape, TEXT("Layer")); }),
			TEXT("Inserting below an edit layer shifts its index.")));
		ASSERT_THAT(AreEqual(2, GetValue<int32>([this] { return Subsystem->GetEditLayerIndex(Landscape, TEXT("Top")); })));
	}

	TEST_METHOD(GetEditLayerIndex_IgnoresCase)
	{
		CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);
		ASSERT_THAT(AreEqual(1, GetValue<int32>([this] { return Subsystem->GetEditLayerIndex(Landscape, TEXT("TOP")); }),
			TEXT("Edit layer names are compared case-insensitively.")));
	}

	TEST_METHOD(GetEditLayerIndex_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->GetEditLayerIndex(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(IsEditLayerVisible_ReturnsVisibility)
	{
		ASSERT_THAT(IsTrue(IsEditLayerVisible(TEXT("Layer"))));
		SetEditLayerVisible(TEXT("Layer"), false);
		ASSERT_THAT(IsFalse(IsEditLayerVisible(TEXT("Layer"))));
	}

	TEST_METHOD(IsEditLayerVisible_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->IsEditLayerVisible(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(IsEditLayerLocked_ReturnsLockState)
	{
		ASSERT_THAT(IsFalse(IsEditLayerLocked(TEXT("Layer"))));
		SetEditLayerLocked(TEXT("Layer"), true);
		ASSERT_THAT(IsTrue(IsEditLayerLocked(TEXT("Layer"))));
	}

	TEST_METHOD(IsEditLayerLocked_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->IsEditLayerLocked(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(SupportsEditLayerHeightmapAlpha_ReturnsSupportPerEditLayerType)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ASSERT_THAT(IsTrue(GetValue<bool>([this] { return Subsystem->SupportsEditLayerHeightmapAlpha(Landscape, TEXT("Layer")); })));
		ASSERT_THAT(IsFalse(GetValue<bool>([this] { return Subsystem->SupportsEditLayerHeightmapAlpha(Landscape, TEXT("Splines")); })));
	}

	TEST_METHOD(SupportsEditLayerHeightmapAlpha_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->SupportsEditLayerHeightmapAlpha(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(SupportsEditLayerWeightmapAlpha_ReturnsSupportPerEditLayerType)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ASSERT_THAT(IsTrue(GetValue<bool>([this] { return Subsystem->SupportsEditLayerWeightmapAlpha(Landscape, TEXT("Layer")); })));
		ASSERT_THAT(IsFalse(GetValue<bool>([this] { return Subsystem->SupportsEditLayerWeightmapAlpha(Landscape, TEXT("Splines")); })));
	}

	TEST_METHOD(SupportsEditLayerWeightmapAlpha_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->SupportsEditLayerWeightmapAlpha(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(GetEditLayerHeightmapAlpha_ReturnsAlpha)
	{
		ASSERT_THAT(IsNear(1.0f, GetEditLayerHeightmapAlpha(TEXT("Layer")), 1e-4f, TEXT("A new edit layer has full heightmap alpha.")));
		SetEditLayerHeightmapAlpha(TEXT("Layer"), -0.25f);
		ASSERT_THAT(IsNear(-0.25f, GetEditLayerHeightmapAlpha(TEXT("Layer")), 1e-4f));
	}

	TEST_METHOD(GetEditLayerHeightmapAlpha_RaisesForUnsupportedEditLayerType)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ExpectRaised([this] { Subsystem->GetEditLayerHeightmapAlpha(Landscape, TEXT("Splines")); }, TEXT("does not support heightmap alpha"));
	}

	TEST_METHOD(GetEditLayerHeightmapAlpha_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->GetEditLayerHeightmapAlpha(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(GetEditLayerWeightmapAlpha_ReturnsAlpha)
	{
		ASSERT_THAT(IsNear(1.0f, GetEditLayerWeightmapAlpha(TEXT("Layer")), 1e-4f, TEXT("A new edit layer has full weightmap alpha.")));
		SetEditLayerWeightmapAlpha(TEXT("Layer"), 0.75f);
		ASSERT_THAT(IsNear(0.75f, GetEditLayerWeightmapAlpha(TEXT("Layer")), 1e-4f));
	}

	TEST_METHOD(GetEditLayerWeightmapAlpha_RaisesForUnsupportedEditLayerType)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ExpectRaised([this] { Subsystem->GetEditLayerWeightmapAlpha(Landscape, TEXT("Splines")); }, TEXT("does not support weightmap alpha"));
	}

	TEST_METHOD(GetEditLayerWeightmapAlpha_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->GetEditLayerWeightmapAlpha(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(CreateEditLayer_AddsEditLayerOnTop)
	{
		const int32 InitialQueueLength = GEditor->Trans->GetQueueLength();
		FName CreatedName = CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);
		ASSERT_THAT(IsTrue(CreatedName == TEXT("Top")));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("Top") })));
		ASSERT_THAT(IsTrue(GetEditLayerType(TEXT("Top")) == ULandscapeEditLayer::StaticClass(),
			TEXT("A None type should create a standard edit layer.")));
		ASSERT_THAT(AreEqual(InitialQueueLength + 1, GEditor->Trans->GetQueueLength(), TEXT("Each call is one transaction.")));
	}

	TEST_METHOD(CreateEditLayer_InsertsAtIndexKeepingActiveEditLayer)
	{
		const int32 InitialQueueLength = GEditor->Trans->GetQueueLength();
		FName CreatedName = CreateEditLayer(TEXT("Bottom"), nullptr, 0);
		ASSERT_THAT(IsTrue(CreatedName == TEXT("Bottom"), TEXT("CreateEditLayer should return the name of the edit layer it inserted.")));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Bottom"), TEXT("Layer") })));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Layer"),
			TEXT("Inserting below the active edit layer must keep the same edit layer active.")));
		ASSERT_THAT(AreEqual(InitialQueueLength + 1, GEditor->Trans->GetQueueLength(), TEXT("Create and reorder must be one transaction.")));
	}

	TEST_METHOD(CreateEditLayer_InsertsAtIndexUpdatingLandscapeModeTargetList)
	{
		CreateEditLayer(TEXT("Bottom"), nullptr, 0);
		ASSERT_THAT(IsTrue(IsLandscapeModeTargetListOnEditLayer(TEXT("Layer")),
			TEXT("The Landscape mode target list must follow the active edit layer to its new index.")));
	}

	TEST_METHOD(CreateEditLayer_InsertsAtIndexKeepingActiveEditLayerWithLandscapeModeClosed)
	{
		ASSERT_THAT(IsTrue(CloseLandscapeMode()));
		CreateEditLayer(TEXT("Bottom"), nullptr, 0);
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Bottom"), TEXT("Layer") })));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Layer"),
			TEXT("Inserting below the active edit layer must keep the same edit layer active.")));
	}

	TEST_METHOD(CreateEditLayer_UndoRemovesInsertedEditLayer)
	{
		CreateEditLayer(TEXT("Bottom"), nullptr, 0);
		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer") }), TEXT("Undo should remove the inserted edit layer.")));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Layer")));
	}

	TEST_METHOD(CreateEditLayer_NoneNameUsesUniqueDefaultName)
	{
		FName CreatedName = CreateEditLayer(NAME_None, nullptr, INDEX_NONE);
		ASSERT_THAT(IsTrue(CreatedName == TEXT("Layer1") && GetEditLayerNames().Last() == CreatedName,
			TEXT("The standard default name 'Layer' is taken, so it should be made unique.")));

		CreatedName = CreateEditLayer(NAME_None, ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ASSERT_THAT(IsTrue(CreatedName == TEXT("Splines")));
		ASSERT_THAT(IsTrue(GetEditLayerType(TEXT("Splines")) == ULandscapeEditLayerSplines::StaticClass()));
	}

	TEST_METHOD(CreateEditLayer_RaisesForDuplicateName)
	{
		const int32 InitialQueueLength = GEditor->Trans->GetQueueLength();
		ExpectRaised([this] { Subsystem->CreateEditLayer(Landscape, TEXT("Layer"), nullptr, INDEX_NONE); },
			TEXT("already has an edit layer named 'Layer'"));
		ASSERT_THAT(AreEqual(InitialQueueLength, GEditor->Trans->GetQueueLength(), TEXT("A raised call must not add a transaction.")));
		ASSERT_THAT(AreEqual(1, GetEditLayerNames().Num()));
	}

	TEST_METHOD(CreateEditLayer_RaisesForAbstractType)
	{
		ExpectRaised([this] { Subsystem->CreateEditLayer(Landscape, TEXT("Abstract"), ULandscapeEditLayerBase::StaticClass(), INDEX_NONE); },
			TEXT("is abstract"));
		ASSERT_THAT(AreEqual(1, GetEditLayerNames().Num()));
	}

	TEST_METHOD(CreateEditLayer_RaisesForIndexOutOfRange)
	{
		ExpectRaised([this] { Subsystem->CreateEditLayer(Landscape, TEXT("TooHigh"), nullptr, 2); }, TEXT("stack index 2 is out of range"));
		ExpectRaised([this] { Subsystem->CreateEditLayer(Landscape, TEXT("Negative"), nullptr, -2); }, TEXT("stack index -2 is out of range"));
		ASSERT_THAT(AreEqual(1, GetEditLayerNames().Num()));
	}

	TEST_METHOD(CreateEditLayer_RaisesForSecondSingleInstanceType)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ExpectRaised([this] { Subsystem->CreateEditLayer(Landscape, TEXT("Splines2"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE); },
			TEXT("only one is allowed"));
		ASSERT_THAT(AreEqual(2, GetEditLayerNames().Num()));
	}

	TEST_METHOD(CreateEditLayer_RaisesAtMaxEditLayerCount)
	{
		const int32 MaxEditLayers = GetDefault<ULandscapeSettings>()->MaxNumberOfLayers;
		while (GetEditLayerNames().Num() < MaxEditLayers)
		{
			ASSERT_THAT(IsFalse(CreateEditLayer(NAME_None, nullptr, INDEX_NONE).IsNone(),
				TEXT("Filling the stack failed; stopping instead of looping.")));
		}
		ExpectRaised([this] { Subsystem->CreateEditLayer(Landscape, TEXT("OneTooMany"), nullptr, INDEX_NONE); },
			TEXT("maximum number of edit layers"));
		ASSERT_THAT(AreEqual(MaxEditLayers, GetEditLayerNames().Num()));
	}

	TEST_METHOD(RenameEditLayer_RenamesAndUndoes)
	{
		RenameEditLayer(TEXT("Layer"), TEXT("Base"));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Base") })));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer") }), TEXT("Undo should restore the old name.")));
	}

	TEST_METHOD(RenameEditLayer_SameNameIsNoOpEvenWhenLocked)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		const int32 InitialQueueLength = GEditor->Trans->GetQueueLength();
		RenameEditLayer(TEXT("Layer"), TEXT("Layer"));
		ASSERT_THAT(AreEqual(InitialQueueLength, GEditor->Trans->GetQueueLength(), TEXT("A no-op must not add a transaction.")));
	}

	TEST_METHOD(RenameEditLayer_RaisesForDuplicateName)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		ExpectRaised([this] { Subsystem->RenameEditLayer(Landscape, TEXT("Layer"), TEXT("Other")); },
			TEXT("already has an edit layer named 'Other'"));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("Other") })));
	}

	TEST_METHOD(RenameEditLayer_CaseOnlyChangeIsNoOp)
	{
		const int32 InitialQueueLength = GEditor->Trans->GetQueueLength();
		RenameEditLayer(TEXT("Layer"), TEXT("LAYER"));
		ASSERT_THAT(AreEqual(InitialQueueLength, GEditor->Trans->GetQueueLength(), TEXT("A no-op must not add a transaction.")));
		// FName equality ignores case, so compare the strings to check the original casing was kept.
		ASSERT_THAT(AreEqual(FString(TEXT("Layer")), GetEditLayerNames()[0].ToString()));
	}

	TEST_METHOD(RenameEditLayer_RaisesForNoneName)
	{
		ExpectRaised([this] { Subsystem->RenameEditLayer(Landscape, TEXT("Layer"), NAME_None); }, TEXT("must not be None"));
	}

	TEST_METHOD(RenameEditLayer_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->RenameEditLayer(Landscape, TEXT("Missing"), TEXT("X")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(RenameEditLayer_RaisesForLockedEditLayer)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		ExpectRaised([this] { Subsystem->RenameEditLayer(Landscape, TEXT("Layer"), TEXT("X")); }, TEXT("is locked"));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer") })));
	}

	TEST_METHOD(DeleteEditLayer_DeletesKeepingActiveEditLayerAndUndoes)
	{
		CreateEditLayer(TEXT("Middle"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);
		SetActiveEditLayer(TEXT("Top"));

		DeleteEditLayer(TEXT("Middle"));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("Top") })));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Top"), TEXT("Deleting another edit layer must keep the active edit layer.")));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("Middle"), TEXT("Top") }),
			TEXT("Undo should restore the deleted edit layer.")));
	}

	TEST_METHOD(DeleteEditLayer_UpdatesLandscapeModeTargetList)
	{
		CreateEditLayer(TEXT("Middle"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);
		SetActiveEditLayer(TEXT("Top"));

		DeleteEditLayer(TEXT("Middle"));
		ASSERT_THAT(IsTrue(IsLandscapeModeTargetListOnEditLayer(TEXT("Top")),
			TEXT("The Landscape mode target list must follow the active edit layer to its new index.")));
	}

	TEST_METHOD(DeleteEditLayer_DeletesKeepingActiveEditLayerWithLandscapeModeClosed)
	{
		CreateEditLayer(TEXT("Middle"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);
		ASSERT_THAT(IsTrue(CloseLandscapeMode()));
		SetActiveEditLayer(TEXT("Top"));

		DeleteEditLayer(TEXT("Middle"));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("Top") })));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Top"), TEXT("Deleting another edit layer must keep the active edit layer.")));
	}

	TEST_METHOD(DeleteEditLayer_ActiveEditLayerFallsToEditLayerBelow)
	{
		CreateEditLayer(TEXT("Lower"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("Upper"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("Top"), nullptr, INDEX_NONE);

		SetActiveEditLayer(TEXT("Upper"));
		DeleteEditLayer(TEXT("Upper"));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Lower"),
			TEXT("Deleting the active edit layer should activate the one below it, not the bottom one.")));

		SetActiveEditLayer(TEXT("Layer"));
		DeleteEditLayer(TEXT("Layer"));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Lower"), TEXT("Deleting the active bottom edit layer should activate the new bottom one.")));
	}

	TEST_METHOD(DeleteEditLayer_RaisesForLastEditLayer)
	{
		ExpectRaised([this] { Subsystem->DeleteEditLayer(Landscape, TEXT("Layer")); }, TEXT("the last edit layer can't be deleted"));
		ASSERT_THAT(AreEqual(1, GetEditLayerNames().Num()));
	}

	TEST_METHOD(DeleteEditLayer_RaisesForUnknownEditLayer)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		ExpectRaised([this] { Subsystem->DeleteEditLayer(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(DeleteEditLayer_RaisesForLockedEditLayer)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		SetEditLayerLocked(TEXT("Other"), true);
		ExpectRaised([this] { Subsystem->DeleteEditLayer(Landscape, TEXT("Other")); }, TEXT("is locked"));
		ASSERT_THAT(AreEqual(2, GetEditLayerNames().Num()));
	}

	TEST_METHOD(MoveEditLayer_ReordersKeepingActiveEditLayerAndUndoes)
	{
		CreateEditLayer(TEXT("B"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("C"), nullptr, INDEX_NONE);
		SetActiveEditLayer(TEXT("B"));

		MoveEditLayer(TEXT("C"), 0);
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("C"), TEXT("Layer"), TEXT("B") })));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("B"), TEXT("Moving edit layers must keep the same edit layer active.")));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("B"), TEXT("C") }),
			TEXT("Undo should restore the old order.")));
	}

	TEST_METHOD(MoveEditLayer_UpdatesLandscapeModeTargetList)
	{
		CreateEditLayer(TEXT("B"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("C"), nullptr, INDEX_NONE);
		SetActiveEditLayer(TEXT("B"));

		MoveEditLayer(TEXT("C"), 0);
		ASSERT_THAT(IsTrue(IsLandscapeModeTargetListOnEditLayer(TEXT("B")),
			TEXT("The Landscape mode target list must follow the active edit layer to its new index.")));
	}

	TEST_METHOD(MoveEditLayer_ReordersKeepingActiveEditLayerWithLandscapeModeClosed)
	{
		CreateEditLayer(TEXT("B"), nullptr, INDEX_NONE);
		CreateEditLayer(TEXT("C"), nullptr, INDEX_NONE);
		ASSERT_THAT(IsTrue(CloseLandscapeMode()));
		SetActiveEditLayer(TEXT("B"));

		MoveEditLayer(TEXT("C"), 0);
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("C"), TEXT("Layer"), TEXT("B") })));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("B"), TEXT("Moving edit layers must keep the same edit layer active.")));
	}

	TEST_METHOD(MoveEditLayer_SameIndexIsNoOpEvenWhenLocked)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		SetEditLayerLocked(TEXT("Other"), true);
		const int32 InitialQueueLength = GEditor->Trans->GetQueueLength();
		MoveEditLayer(TEXT("Other"), 1);
		ASSERT_THAT(AreEqual(InitialQueueLength, GEditor->Trans->GetQueueLength(), TEXT("A no-op must not add a transaction.")));
	}

	TEST_METHOD(MoveEditLayer_RaisesForIndexOutOfRange)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		ExpectRaised([this] { Subsystem->MoveEditLayer(Landscape, TEXT("Other"), 2); }, TEXT("stack index 2 is out of range"));
		ExpectRaised([this] { Subsystem->MoveEditLayer(Landscape, TEXT("Other"), -1); }, TEXT("stack index -1 is out of range"));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("Other") })));
	}

	TEST_METHOD(MoveEditLayer_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->MoveEditLayer(Landscape, TEXT("Missing"), 0); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(MoveEditLayer_RaisesForLockedEditLayer)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		SetEditLayerLocked(TEXT("Other"), true);
		ExpectRaised([this] { Subsystem->MoveEditLayer(Landscape, TEXT("Other"), 0); }, TEXT("is locked"));
		ASSERT_THAT(IsTrue(GetEditLayerNames() == TArray<FName>({ TEXT("Layer"), TEXT("Other") })));
	}

	TEST_METHOD(SetEditLayerVisible_HidesAndUndoes)
	{
		SetEditLayerVisible(TEXT("Layer"), false);
		ASSERT_THAT(IsFalse(IsEditLayerVisible(TEXT("Layer"))));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(IsEditLayerVisible(TEXT("Layer")), TEXT("Undo should restore visibility.")));
	}

	TEST_METHOD(SetEditLayerVisible_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->SetEditLayerVisible(Landscape, TEXT("Missing"), false); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(SetEditLayerVisible_RaisesForLockedEditLayer)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		ExpectRaised([this] { Subsystem->SetEditLayerVisible(Landscape, TEXT("Layer"), false); }, TEXT("is locked"));
		ASSERT_THAT(IsTrue(IsEditLayerVisible(TEXT("Layer"))));
	}

	TEST_METHOD(SetEditLayerLocked_LocksAndUndoes)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		ASSERT_THAT(IsTrue(IsEditLayerLocked(TEXT("Layer"))));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsFalse(IsEditLayerLocked(TEXT("Layer")), TEXT("Undo should restore the lock state.")));
	}

	TEST_METHOD(SetEditLayerLocked_UnlocksAndUndoes)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		SetEditLayerLocked(TEXT("Layer"), false);
		ASSERT_THAT(IsFalse(IsEditLayerLocked(TEXT("Layer"))));
		ExpectNotRaised([this] { Subsystem->RenameEditLayer(Landscape, TEXT("Layer"), TEXT("Base")); },
			TEXT("An unlocked edit layer can be edited again."));

		GEditor->UndoTransaction();
		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(IsEditLayerLocked(TEXT("Layer")), TEXT("Undoing the unlock should lock the edit layer again.")));
	}

	TEST_METHOD(SetEditLayerLocked_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->SetEditLayerLocked(Landscape, TEXT("Missing"), true); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(SetEditLayerHeightmapAlpha_SetsAndUndoes)
	{
		ExpectNotRaised([this] { Subsystem->SetEditLayerHeightmapAlpha(Landscape, TEXT("Layer"), -1.0f); }, TEXT("-1 is inside the range."));
		SetEditLayerHeightmapAlpha(TEXT("Layer"), -0.5f);
		ASSERT_THAT(IsNear(-0.5f, GetEditLayerHeightmapAlpha(TEXT("Layer")), 1e-4f));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsNear(-1.0f, GetEditLayerHeightmapAlpha(TEXT("Layer")), 1e-4f, TEXT("Undo should restore the previous alpha.")));
	}

	TEST_METHOD(SetEditLayerHeightmapAlpha_RaisesForOutOfRange)
	{
		ExpectRaised([this] { Subsystem->SetEditLayerHeightmapAlpha(Landscape, TEXT("Layer"), 1.5f); }, TEXT("outside the valid range [-1, 1]"));
		ASSERT_THAT(IsNear(1.0f, GetEditLayerHeightmapAlpha(TEXT("Layer")), 1e-4f, TEXT("A rejected value must not be clamped and applied.")));
	}

	TEST_METHOD(SetEditLayerHeightmapAlpha_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->SetEditLayerHeightmapAlpha(Landscape, TEXT("Missing"), 0.5f); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(SetEditLayerHeightmapAlpha_RaisesForUnsupportedEditLayerType)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ExpectRaised([this] { Subsystem->SetEditLayerHeightmapAlpha(Landscape, TEXT("Splines"), 0.5f); }, TEXT("does not support heightmap alpha"));
	}

	TEST_METHOD(SetEditLayerHeightmapAlpha_RaisesForLockedEditLayer)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		ExpectRaised([this] { Subsystem->SetEditLayerHeightmapAlpha(Landscape, TEXT("Layer"), 0.5f); }, TEXT("is locked"));
		ASSERT_THAT(IsNear(1.0f, GetEditLayerHeightmapAlpha(TEXT("Layer")), 1e-4f));
	}

	TEST_METHOD(SetEditLayerWeightmapAlpha_SetsAndUndoes)
	{
		ExpectNotRaised([this] { Subsystem->SetEditLayerWeightmapAlpha(Landscape, TEXT("Layer"), 0.0f); }, TEXT("0 is inside the range."));
		SetEditLayerWeightmapAlpha(TEXT("Layer"), 0.25f);
		ASSERT_THAT(IsNear(0.25f, GetEditLayerWeightmapAlpha(TEXT("Layer")), 1e-4f));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsNear(0.0f, GetEditLayerWeightmapAlpha(TEXT("Layer")), 1e-4f, TEXT("Undo should restore the previous alpha.")));
	}

	TEST_METHOD(SetEditLayerWeightmapAlpha_RaisesForOutOfRange)
	{
		ExpectRaised([this] { Subsystem->SetEditLayerWeightmapAlpha(Landscape, TEXT("Layer"), -0.1f); }, TEXT("outside the valid range [0, 1]"));
		ASSERT_THAT(IsNear(1.0f, GetEditLayerWeightmapAlpha(TEXT("Layer")), 1e-4f, TEXT("A rejected value must not be clamped and applied.")));
	}

	TEST_METHOD(SetEditLayerWeightmapAlpha_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->SetEditLayerWeightmapAlpha(Landscape, TEXT("Missing"), 0.5f); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(SetEditLayerWeightmapAlpha_RaisesForUnsupportedEditLayerType)
	{
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ExpectRaised([this] { Subsystem->SetEditLayerWeightmapAlpha(Landscape, TEXT("Splines"), 0.5f); }, TEXT("does not support weightmap alpha"));
	}

	TEST_METHOD(SetEditLayerWeightmapAlpha_RaisesForLockedEditLayer)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		ExpectRaised([this] { Subsystem->SetEditLayerWeightmapAlpha(Landscape, TEXT("Layer"), 0.5f); }, TEXT("is locked"));
		ASSERT_THAT(IsNear(1.0f, GetEditLayerWeightmapAlpha(TEXT("Layer")), 1e-4f));
	}

	TEST_METHOD(GetActiveEditLayer_ReturnsSelectedEditLayer)
	{
		ASSERT_THAT(IsTrue(CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE) == TEXT("Other"),
			TEXT("SetSelectedEditLayerIndex below needs a second edit layer.")));
		Landscape->SetSelectedEditLayerIndex(1);
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Other")));
	}

	TEST_METHOD(SetActiveEditLayer_SelectsEditLayerWithoutTransaction)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Layer")));

		const int32 InitialQueueLength = GEditor->Trans->GetQueueLength();
		SetActiveEditLayer(TEXT("Other"));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Other")));
		ASSERT_THAT(AreEqual(1, Landscape->GetSelectedEditLayerIndex(), TEXT("Landscape mode reads the selected edit layer index.")));
		ASSERT_THAT(AreEqual(InitialQueueLength, GEditor->Trans->GetQueueLength(), TEXT("Selecting an edit layer creates no undo entry.")));
	}

	TEST_METHOD(SetActiveEditLayer_UpdatesLandscapeModeTargetList)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		SetActiveEditLayer(TEXT("Other"));
		ASSERT_THAT(IsTrue(IsLandscapeModeTargetListOnEditLayer(TEXT("Other")),
			TEXT("The Landscape mode target list must be rebuilt for the newly selected edit layer.")));
	}

	TEST_METHOD(SetActiveEditLayer_SelectsEditLayerWithLandscapeModeClosed)
	{
		CreateEditLayer(TEXT("Other"), nullptr, INDEX_NONE);
		ASSERT_THAT(IsTrue(CloseLandscapeMode()));

		SetActiveEditLayer(TEXT("Other"));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Other")));
		ASSERT_THAT(AreEqual(1, Landscape->GetSelectedEditLayerIndex()));
	}

	TEST_METHOD(SetActiveEditLayer_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->SetActiveEditLayer(Landscape, TEXT("Missing")); }, TEXT("no edit layer named 'Missing'"));
		ASSERT_THAT(IsTrue(GetActiveEditLayer() == TEXT("Layer")));
	}

	TEST_METHOD(CreateLandscape_CreatesFlatLandscapeWithTargetLayersFromMaterial)
	{
		UMaterial* Material = CreateMaterialWithTargetLayers({ TEXT("Grass"), TEXT("Rock") });
		ALandscape* Created = CreateLandscapeThroughSubsystem(FVector(1000.0, 2000.0, 300.0), FVector(100.0, 100.0, 50.0), FIntPoint(2, 3), 1, 7, Material);
		ASSERT_THAT(IsNotNull(Created));

		ASSERT_THAT(IsTrue(Created->GetEditLayersConst().Num() == 1 && Created->GetEditLayersConst()[0]->GetName() == TEXT("Layer"),
			TEXT("A created landscape has the default edit layer.")));
		ASSERT_THAT(IsTrue(GetTargetLayerNamesOf(Created) == TArray<FName>({ TEXT("Grass"), TEXT("Rock") })));
		ASSERT_THAT(IsNull(Created->GetTargetLayers()[TEXT("Grass")].LayerInfoObj.Get(), TEXT("Target layers are created without layer info.")));
		ASSERT_THAT(IsTrue(Created->GetLandscapeMaterial() == Material));
		ASSERT_THAT(IsTrue(Created->GetActorRelativeScale3D().Equals(FVector(100.0, 100.0, 50.0))));

		ASSERT_THAT(IsTrue(GetValue<FIntPoint>([this, Created] { return Subsystem->GetLandscapeResolution(Created); }) == FIntPoint(15, 22)));
		const FBox Bounds = Created->GetLoadedBounds();
		ASSERT_THAT(IsTrue(FVector2D(Bounds.GetCenter()).Equals(FVector2D(1000.0, 2000.0), 0.01), TEXT("Location is the centre of the landscape.")));
		ASSERT_THAT(IsTrue(FVector2D(Bounds.GetSize()).Equals(FVector2D(1400.0, 2100.0), 0.01)));
		ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(Created->GetActorLocation().Z, 300.0)));
		ASSERT_THAT(IsTrue(GetValue<TArray<ALandscape*>>([this] { return Subsystem->GetLandscapes(); }).Contains(Created)));
	}

	TEST_METHOD(CreateLandscape_IsUndoable)
	{
		ALandscape* Created = CreateLandscapeThroughSubsystem(FVector::ZeroVector, FVector(100.0), FIntPoint(1, 1), 1, 7, nullptr);
		ASSERT_THAT(IsNotNull(Created));
		ASSERT_THAT(AreEqual(2, GetValue<TArray<ALandscape*>>([this] { return Subsystem->GetLandscapes(); }).Num()));

		GEditor->UndoTransaction();
		ASSERT_THAT(AreEqual(1, GetValue<TArray<ALandscape*>>([this] { return Subsystem->GetLandscapes(); }).Num(), TEXT("Undo removes the created landscape.")));
	}

	TEST_METHOD(CreateLandscape_RaisesForInvalidQuadsPerSection)
	{
		ExpectRaised([this] { Subsystem->CreateLandscape(FVector::ZeroVector, FRotator::ZeroRotator, FVector(100.0), FIntPoint(1, 1), 1, 10, nullptr, 2); },
			TEXT("quads per section 10 is not valid"));
		ASSERT_THAT(AreEqual(1, GetValue<TArray<ALandscape*>>([this] { return Subsystem->GetLandscapes(); }).Num()));
	}

	TEST_METHOD(CreateLandscape_RaisesForInvalidSectionsPerComponent)
	{
		ExpectRaised([this] { Subsystem->CreateLandscape(FVector::ZeroVector, FRotator::ZeroRotator, FVector(100.0), FIntPoint(1, 1), 3, 7, nullptr, 2); },
			TEXT("sections per component 3 is not valid"));
	}

	TEST_METHOD(CreateLandscape_RaisesForComponentCountOutOfRange)
	{
		ExpectRaised([this] { Subsystem->CreateLandscape(FVector::ZeroVector, FRotator::ZeroRotator, FVector(100.0), FIntPoint(0, 1), 1, 7, nullptr, 2); },
			TEXT("component count 0x1 is out of range"));
		ExpectRaised([this] { Subsystem->CreateLandscape(FVector::ZeroVector, FRotator::ZeroRotator, FVector(100.0), FIntPoint(1, 1000), 1, 7, nullptr, 2); },
			TEXT("component count 1x1000 is out of range"));
	}

	TEST_METHOD(CreateLandscape_RaisesForZeroScale)
	{
		ExpectRaised([this] { Subsystem->CreateLandscape(FVector::ZeroVector, FRotator::ZeroRotator, FVector(100.0, 100.0, 0.0), FIntPoint(1, 1), 1, 7, nullptr, 2); },
			TEXT("must be non-zero on every axis"));
	}

	TEST_METHOD(DeleteLandscape_DestroysLandscape)
	{
		ExpectNotRaised([this] { Subsystem->DeleteLandscape(Landscape); });
		ASSERT_THAT(IsFalse(IsValid(Landscape)));
		ASSERT_THAT(AreEqual(0, GetValue<TArray<ALandscape*>>([this] { return Subsystem->GetLandscapes(); }).Num()));
		Landscape = nullptr;
	}

	TEST_METHOD(DeleteLandscape_IsUndoable)
	{
		ExpectNotRaised([this] { Subsystem->DeleteLandscape(Landscape); });
		Landscape = nullptr;

		GEditor->UndoTransaction();
		const TArray<ALandscape*> Landscapes = GetValue<TArray<ALandscape*>>([this] { return Subsystem->GetLandscapes(); });
		ASSERT_THAT(AreEqual(1, Landscapes.Num(), TEXT("Undo restores the landscape.")));
		Landscape = Landscapes[0];
	}

	TEST_METHOD(GetLandscapeLayout_DescribesTestLandscape)
	{
		// The fixture landscape is 2x2 components of 1 section with 7 quads, centred on the origin at scale 100.
		ASSERT_THAT(IsTrue(GetValue<FIntPoint>([this] { return Subsystem->GetLandscapeComponentCount(Landscape); }) == FIntPoint(2, 2)));
		ASSERT_THAT(IsTrue(GetValue<FIntPoint>([this] { return Subsystem->GetLandscapeResolution(Landscape); }) == FIntPoint(15, 15)));
	}

	TEST_METHOD(LandscapeGetLoadedBounds_IsReflectedForPython)
	{
		// The subsystem has no bounds getter: scripts read the world-space bounds of the loaded components from the actor.
		const UFunction* Function = ALandscape::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(ALandscape, GetLoadedBounds));
		ASSERT_THAT(IsNotNull(Function));
		ASSERT_THAT(IsTrue(Function->HasMetaData(TEXT("PythonCallable")) && !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable)));

		const FBox Bounds = Landscape->GetLoadedBounds();
		ASSERT_THAT(IsTrue(FVector2D(Bounds.Min).Equals(FVector2D(-700.0, -700.0), 0.01) && FVector2D(Bounds.Max).Equals(FVector2D(700.0, 700.0), 0.01),
			FString::Printf(TEXT("Bounds were %s"), *Bounds.ToString())));

		ASSERT_THAT(IsTrue(GetDefault<ALandscape>()->GetLoadedBounds().IsValid == 0, TEXT("A landscape without landscape info has no bounds and must not crash.")));
	}

	TEST_METHOD(LandscapeMaterialAttribute_IsUndoable)
	{
		// Python assigns landscape.landscape_material by invoking the property's BlueprintSetter through reflection, which the subsystem
		// relies on instead of wrapping. The test takes the same route, so it needs no export of the setter.
		UMaterial* Material = CreateMaterialWithTargetLayers({ TEXT("Grass") });
		UMaterialInterface* const InitialMaterial = Landscape->LandscapeMaterial;
		ASSERT_THAT(IsTrue(InitialMaterial != Material));

		{
			const FScopedTransaction Transaction(INVTEXT("Set landscape material"));
			// AActor::ProcessEvent runs nothing in a world whose actors aren't initialised unless this guard is active; the Python glue sets it around every call.
			FEditorScriptExecutionGuard ScriptGuard;
			UFunction* Setter = Landscape->FindFunctionChecked(GET_FUNCTION_NAME_CHECKED(ALandscapeProxy, EditorSetLandscapeMaterial));
			struct { UMaterialInterface* NewLandscapeMaterial; } Params{ Material };
			Landscape->ProcessEvent(Setter, &Params);
		}
		ASSERT_THAT(IsTrue(Landscape->LandscapeMaterial == Material));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(Landscape->LandscapeMaterial == InitialMaterial, TEXT("The engine setter must call Modify() so the attribute write is undoable.")));
	}

	TEST_METHOD(RetrieveTargetLayerNamesFromMaterial_ReturnsLayersTheMaterialSamples)
	{
		UMaterial* Material = CreateMaterialWithTargetLayers({ TEXT("Grass"), TEXT("Rock") });
		ASSERT_THAT(IsTrue(GetValue<TArray<FName>>([this, Material] { return Subsystem->RetrieveTargetLayerNamesFromMaterial(Material); }) == TArray<FName>({ TEXT("Grass"), TEXT("Rock") })));
	}

	TEST_METHOD(RetrieveTargetLayerNamesFromMaterial_RaisesForNoneMaterial)
	{
		ExpectRaised([this] { Subsystem->RetrieveTargetLayerNamesFromMaterial(nullptr); }, TEXT("material is None"));
	}

	TEST_METHOD(AddTargetLayer_AddsTargetLayerWithoutLayerInfo)
	{
		const TArray<FName> InitialNames = GetTargetLayerNamesOf(Landscape);
		AddTargetLayer(TEXT("Grass"), nullptr);

		TArray<FName> Names;
		ExpectNotRaised([this, &Names] { Names = Subsystem->GetTargetLayerNames(Landscape); });
		ASSERT_THAT(AreEqual(InitialNames.Num() + 1, Names.Num()));
		ASSERT_THAT(IsTrue(Names.Contains(TEXT("Grass"))));
		ASSERT_THAT(IsNull(GetValue<ULandscapeLayerInfoObject*>([this] { return Subsystem->GetTargetLayerInfo(Landscape, TEXT("Grass")); })));
		ASSERT_THAT(IsTrue(Landscape->GetLandscapeInfo()->GetLayerInfoIndex(FName(TEXT("Grass"))) != INDEX_NONE, TEXT("The landscape info lists the new target layer.")));
	}

	TEST_METHOD(AddTargetLayer_AddsTargetLayerWithLayerInfo)
	{
		ULandscapeLayerInfoObject* LayerInfo = CreateTransientLayerInfo(TEXT("Grass"));
		AddTargetLayer(TEXT("Grass"), LayerInfo);
		ASSERT_THAT(IsTrue(GetValue<ULandscapeLayerInfoObject*>([this] { return Subsystem->GetTargetLayerInfo(Landscape, TEXT("Grass")); }) == LayerInfo));
		ASSERT_THAT(IsTrue(Landscape->GetLandscapeInfo()->GetLayerInfoByName(TEXT("Grass")) == LayerInfo));
	}

	TEST_METHOD(AddTargetLayer_IsUndoable)
	{
		AddTargetLayer(TEXT("Grass"), nullptr);
		GEditor->UndoTransaction();
		ASSERT_THAT(IsFalse(GetTargetLayerNamesOf(Landscape).Contains(TEXT("Grass"))));
	}

	TEST_METHOD(AddTargetLayer_RaisesForExistingName)
	{
		AddTargetLayer(TEXT("Grass"), nullptr);
		ExpectRaised([this] { Subsystem->AddTargetLayer(Landscape, TEXT("Grass"), nullptr); }, TEXT("already has a target layer named 'Grass'"));
	}

	TEST_METHOD(AddTargetLayer_RaisesForLayerInfoOfAnotherLayer)
	{
		ULandscapeLayerInfoObject* RockLayerInfo = CreateTransientLayerInfo(TEXT("Rock"));
		ExpectRaised([this, RockLayerInfo] { Subsystem->AddTargetLayer(Landscape, TEXT("Grass"), RockLayerInfo); }, TEXT("is for layer 'Rock', not 'Grass'"));
		ASSERT_THAT(IsFalse(GetTargetLayerNamesOf(Landscape).Contains(TEXT("Grass"))));
	}

	TEST_METHOD(RemoveTargetLayer_RemovesTargetLayerAndIsUndoable)
	{
		AddTargetLayer(TEXT("Grass"), CreateTransientLayerInfo(TEXT("Grass")));
		ExpectNotRaised([this] { Subsystem->RemoveTargetLayer(Landscape, TEXT("Grass")); });
		ASSERT_THAT(IsFalse(GetTargetLayerNamesOf(Landscape).Contains(TEXT("Grass"))));
		ASSERT_THAT(IsTrue(Landscape->GetLandscapeInfo()->GetLayerInfoIndex(FName(TEXT("Grass"))) == INDEX_NONE));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(GetTargetLayerNamesOf(Landscape).Contains(TEXT("Grass")), TEXT("Undo restores the target layer.")));
	}

	TEST_METHOD(RemoveTargetLayer_RaisesForUnknownTargetLayer)
	{
		ExpectRaised([this] { Subsystem->RemoveTargetLayer(Landscape, TEXT("Missing")); }, TEXT("no target layer named 'Missing'"));
	}

	TEST_METHOD(RemoveTargetLayer_DeletesWeightDataFromEveryEditLayer)
	{
		ULandscapeLayerInfoObject* LayerInfo = CreateTransientLayerInfo(TEXT("Grass"));
		AddTargetLayer(TEXT("Grass"), LayerInfo);
		ExpectNotRaised([this] { Subsystem->CreateEditLayer(Landscape, TEXT("Second"), nullptr, INDEX_NONE); });
		FillTargetLayerOnEveryEditLayer(LayerInfo);
		ASSERT_THAT(AreEqual(2, CountEditLayersUsingLayerInfo(LayerInfo), TEXT("Both edit layers hold weight data before the removal.")));

		ExpectNotRaised([this] { Subsystem->RemoveTargetLayer(Landscape, TEXT("Grass")); });
		ASSERT_THAT(AreEqual(0, CountEditLayersUsingLayerInfo(LayerInfo), TEXT("No edit layer keeps weight data for the removed target layer.")));
	}

	TEST_METHOD(SetTargetLayerInfo_AssignsAndClearsLayerInfo)
	{
		AddTargetLayer(TEXT("Grass"), nullptr);
		ULandscapeLayerInfoObject* LayerInfo = CreateTransientLayerInfo(TEXT("Grass"));

		ExpectNotRaised([this, LayerInfo] { Subsystem->SetTargetLayerInfo(Landscape, TEXT("Grass"), LayerInfo); });
		ASSERT_THAT(IsTrue(GetValue<ULandscapeLayerInfoObject*>([this] { return Subsystem->GetTargetLayerInfo(Landscape, TEXT("Grass")); }) == LayerInfo));
		ASSERT_THAT(IsTrue(Landscape->GetLandscapeInfo()->GetLayerInfoByName(TEXT("Grass")) == LayerInfo));

		ExpectNotRaised([this] { Subsystem->SetTargetLayerInfo(Landscape, TEXT("Grass"), nullptr); });
		ASSERT_THAT(IsNull(GetValue<ULandscapeLayerInfoObject*>([this] { return Subsystem->GetTargetLayerInfo(Landscape, TEXT("Grass")); })));
		ASSERT_THAT(IsTrue(GetTargetLayerNamesOf(Landscape).Contains(TEXT("Grass")), TEXT("Clearing the layer info keeps the target layer.")));
	}

	TEST_METHOD(SetTargetLayerInfo_IsUndoable)
	{
		AddTargetLayer(TEXT("Grass"), nullptr);
		ULandscapeLayerInfoObject* LayerInfo = CreateTransientLayerInfo(TEXT("Grass"));
		ExpectNotRaised([this, LayerInfo] { Subsystem->SetTargetLayerInfo(Landscape, TEXT("Grass"), LayerInfo); });

		GEditor->UndoTransaction();
		ASSERT_THAT(IsNull(Landscape->GetTargetLayers()[TEXT("Grass")].LayerInfoObj.Get()));
	}

	TEST_METHOD(SetTargetLayerInfo_RaisesForLayerInfoOfAnotherLayer)
	{
		ULandscapeLayerInfoObject* GrassLayerInfo = CreateTransientLayerInfo(TEXT("Grass"));
		AddTargetLayer(TEXT("Grass"), GrassLayerInfo);
		AddTargetLayer(TEXT("Rock"), nullptr);
		ExpectRaised([this, GrassLayerInfo] { Subsystem->SetTargetLayerInfo(Landscape, TEXT("Rock"), GrassLayerInfo); }, TEXT("is for layer 'Grass', not 'Rock'"));
		ASSERT_THAT(IsNull(Landscape->GetTargetLayers()[TEXT("Rock")].LayerInfoObj.Get()));
		ExpectRaised([this] { Subsystem->SetTargetLayerInfo(Landscape, TEXT("Missing"), nullptr); }, TEXT("no target layer named 'Missing'"));
	}

	TEST_METHOD(LayerInfoFunctions_AreReflectedForPython)
	{
		// A target layer's settings live on its layer info asset, whose own getters and setters are the script surface for them.
		// The setters that take an EPropertyChangeType are overloaded, so GET_FUNCTION_NAME_STRING_CHECKED can't name them.
		const UClass* LayerInfoClass = ULandscapeLayerInfoObject::StaticClass();
		for (const TCHAR* FunctionName : {
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetLayerName),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetBlendMethod), GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, SetBlendMethod),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetBlendGroup), GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, SetBlendGroup),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetPhysicalMaterial), GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, SetPhysicalMaterial),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetHardness), TEXT("SetHardness"),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetLayerUsageDebugColor), TEXT("SetLayerUsageDebugColor"),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetMinimumCollisionRelevanceWeight), TEXT("SetMinimumCollisionRelevanceWeight"),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetSplineFalloffModulationTexture), GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, SetSplineFalloffModulationTexture),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetSplineFalloffModulationColorMask), GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, SetSplineFalloffModulationColorMask),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetSplineFalloffModulationTiling), TEXT("SetSplineFalloffModulationTiling"),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetSplineFalloffModulationBias), TEXT("SetSplineFalloffModulationBias"),
			GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeLayerInfoObject, GetSplineFalloffModulationScale), TEXT("SetSplineFalloffModulationScale") })
		{
			const UFunction* Function = LayerInfoClass->FindFunctionByName(FunctionName);
			if (Function == nullptr)
			{
				Assert.Fail(FString::Printf(TEXT("ULandscapeLayerInfoObject::%s is not a UFUNCTION."), FunctionName));
			}
			else if (!Function->HasMetaData(TEXT("PythonCallable")) || Function->HasAnyFunctionFlags(FUNC_BlueprintCallable))
			{
				Assert.Fail(FString::Printf(TEXT("ULandscapeLayerInfoObject::%s must be PythonCallable and not BlueprintCallable."), FunctionName));
			}
		}

		// Landscapes match the asset to a target layer by its layer name, so scripts must not rename it.
		ASSERT_THAT(IsNull(LayerInfoClass->FindFunctionByName(TEXT("SetLayerName"))));
	}

	TEST_METHOD(LayerInfoSetters_RecordUndoAndRefreshTheLandscape)
	{
		ULandscapeLayerInfoObject* LayerInfo = CreateTransientLayerInfo(TEXT("Grass"));
		AddTargetLayer(TEXT("Grass"), LayerInfo);
		const float InitialHardness = LayerInfo->GetHardness();
		const ELandscapeTargetLayerBlendMethod InitialBlendMethod = LayerInfo->GetBlendMethod();
		const FLinearColor InitialDebugColor = LayerInfo->GetLayerUsageDebugColor();
		const ELandscapeTargetLayerBlendMethod NewBlendMethod = InitialBlendMethod == ELandscapeTargetLayerBlendMethod::None
			? ELandscapeTargetLayerBlendMethod::PremultipliedAlphaBlending : ELandscapeTargetLayerBlendMethod::None;

		{
			// The script-facing setters record into whatever transaction is open, as a Python script run through execute_python has.
			const FScopedTransaction Transaction(INVTEXT("Set layer info settings"));
			LayerInfo->SetHardness(0.75f);
			LayerInfo->SetBlendMethod(NewBlendMethod);
			LayerInfo->SetLayerUsageDebugColor(FLinearColor::Red);
		}
		ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(LayerInfo->GetHardness(), 0.75f)));
		ASSERT_THAT(IsTrue(LayerInfo->GetBlendMethod() == NewBlendMethod));
		ASSERT_THAT(IsTrue(LayerInfo->GetLayerUsageDebugColor().Equals(FLinearColor::Red)));
		ASSERT_THAT(IsTrue(Landscape->GetLandscapeInfo()->GetLayerInfoByName(TEXT("Grass")) == LayerInfo, TEXT("The landscape still maps the target layer to the asset.")));

		GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(LayerInfo->GetHardness(), InitialHardness)));
		ASSERT_THAT(IsTrue(LayerInfo->GetBlendMethod() == InitialBlendMethod));
		ASSERT_THAT(IsTrue(LayerInfo->GetLayerUsageDebugColor().Equals(InitialDebugColor)));
	}

	TEST_METHOD(CreateTargetLayerInfo_CreatesAssetInFolder)
	{
		ULandscapeLayerInfoObject* LayerInfo = nullptr;
		ExpectNotRaised([this, &LayerInfo] { LayerInfo = Subsystem->CreateTargetLayerInfo(TEXT("Grass"), TestAssetFolder); });
		ASSERT_THAT(IsNotNull(LayerInfo));
		ON_SCOPE_EXIT
		{
			DiscardCreatedLayerInfo(LayerInfo);
		};

		ASSERT_THAT(IsTrue(LayerInfo->GetLayerName() == TEXT("Grass")));
		ASSERT_THAT(IsTrue(LayerInfo->GetPackage()->GetName() == TestAssetFolder / TEXT("Grass_LayerInfo"), LayerInfo->GetPackage()->GetName()));
		ASSERT_THAT(IsTrue(LayerInfo->HasAnyFlags(RF_Public | RF_Standalone)));

		// The new asset can be assigned straight away.
		AddTargetLayer(TEXT("Grass"), LayerInfo);
		ASSERT_THAT(IsTrue(GetValue<ULandscapeLayerInfoObject*>([this] { return Subsystem->GetTargetLayerInfo(Landscape, TEXT("Grass")); }) == LayerInfo));
	}

	TEST_METHOD(CreateTargetLayerInfo_RaisesForExistingAsset)
	{
		ULandscapeLayerInfoObject* LayerInfo = nullptr;
		ExpectNotRaised([this, &LayerInfo] { LayerInfo = Subsystem->CreateTargetLayerInfo(TEXT("Rock"), TestAssetFolder); });
		ASSERT_THAT(IsNotNull(LayerInfo));
		ON_SCOPE_EXIT
		{
			DiscardCreatedLayerInfo(LayerInfo);
		};

		ExpectRaised([this] { Subsystem->CreateTargetLayerInfo(TEXT("Rock"), TestAssetFolder); }, TEXT("already exists"));
	}

	TEST_METHOD(CreateTargetLayerInfo_RaisesForInvalidFolder)
	{
		ExpectRaised([this] { Subsystem->CreateTargetLayerInfo(TEXT("Grass"), TEXT("NotAContentFolder")); }, TEXT("is not a valid content folder"));
		ExpectRaised([this] { Subsystem->CreateTargetLayerInfo(NAME_None, TestAssetFolder); }, TEXT("must not be None"));
	}

	TEST_METHOD(GetTargetLayerInfoDefaultFolder_IsAContentFolder)
	{
		const FString Folder = GetValue<FString>([this] { return Subsystem->GetTargetLayerInfoDefaultFolder(); });
		ASSERT_THAT(IsFalse(Folder.IsEmpty()));
		ASSERT_THAT(IsFalse(Folder.EndsWith(TEXT("/"))));
		ASSERT_THAT(IsTrue(FPackageName::IsValidLongPackageName(Folder / TEXT("Grass_LayerInfo")), Folder));
	}

	TEST_METHOD(ExportHeightmapToFile_WritesEditLayerAndMergedHeights)
	{
		const FString EditLayerFile = TestFilePath(TEXT("Layer.png"));
		ExpectNotRaised([this, &EditLayerFile] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Layer"), EditLayerFile, true); });
		ASSERT_THAT(IsTrue(IFileManager::Get().FileExists(*EditLayerFile)));
		FLandscapeTiledImage ExportedImage;
		ASSERT_THAT(IsTrue(ExportedImage.Load<uint16>(*EditLayerFile).ResultCode != ELandscapeImportResult::Error));
		ASSERT_THAT(IsTrue(ExportedImage.GetResolution() == FIntPoint(15, 15)));

		const FString MergedFile = TestFilePath(TEXT("Merged.r16"));
		ExpectNotRaised([this, &MergedFile] { Subsystem->ExportHeightmapToFile(Landscape, NAME_None, MergedFile, true); });
		ASSERT_THAT(IsTrue(IFileManager::Get().FileExists(*MergedFile)));
		ASSERT_THAT(AreEqual(static_cast<int64>(15 * 15 * sizeof(uint16)), IFileManager::Get().FileSize(*MergedFile)));
	}

	TEST_METHOD(ExportHeightmapToFile_RaisesForUnknownExtension)
	{
		const FString File = TestFilePath(TEXT("Layer.txt"));
		ExpectRaised([this, &File] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Layer"), File, true); }, TEXT("has no heightmap file format for extension '.txt'"));
		ASSERT_THAT(IsFalse(IFileManager::Get().FileExists(*File)));
	}

	TEST_METHOD(ExportHeightmapToFile_RaisesForUnknownEditLayer)
	{
		ExpectRaised([this] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Missing"), TestFilePath(TEXT("Missing.png")), true); }, TEXT("no edit layer named 'Missing'"));
	}

	TEST_METHOD(ExportHeightmapToFile_RaisesForTiledExportWithoutWorldPartition)
	{
		ExpectRaised([this] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Layer"), TestFilePath(TEXT("Tiled.png")), false); }, TEXT("needs a World Partition landscape"));
	}

	TEST_METHOD(ExportHeightmapToFile_RaisesWhenTheFileCannotBeWritten)
	{
		// A folder in the file's place makes the file format's write fail; the formats report nothing themselves.
		const FString File = TestFilePath(TEXT("Blocked.png"));
		ASSERT_THAT(IsTrue(IFileManager::Get().MakeDirectory(*File, /*Tree = */true)));
		ExpectRaised([this, &File] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Layer"), File, true); }, TEXT("could not be written"));
	}

	TEST_METHOD(ImportHeightmapFromFile_RoundTripsThroughExport)
	{
		const FString File = ExportHeightRamp(TEXT("RoundTrip.png"));
		CreateEditLayer(TEXT("Detail"), nullptr, INDEX_NONE);
		ExpectNotRaised([this, &File] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Detail"), File, false, false); });
		AssertNearlyEqualArrays(GetHeightmapData(TEXT("Layer")), GetHeightmapData(TEXT("Detail")), 0.01, TEXT("Heights imported from the exported file"));
	}

	TEST_METHOD(ImportHeightmapFromFile_FlipsRowsOnRequest)
	{
		// A ramp along Y, so a vertical flip is visible: row Y becomes row 14 - Y.
		const TArray<double> Heights = MakeHeights(FIntPoint(15, 15), [](int32, int32 Y) { return Y * 100.0; });
		ExpectNotRaised([this, &Heights] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), Heights); });
		const FString File = TestFilePath(TEXT("Flip.png"));
		ExpectNotRaised([this, &File] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Layer"), File, true); });

		CreateEditLayer(TEXT("Detail"), nullptr, INDEX_NONE);
		ExpectNotRaised([this, &File] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Detail"), File, false, true); });
		const TArray<double> Flipped = MakeHeights(FIntPoint(15, 15), [](int32, int32 Y) { return (14 - Y) * 100.0; });
		AssertNearlyEqualArrays(Flipped, GetHeightmapData(TEXT("Detail")), 0.01, TEXT("Heights imported with bFlipY"));
	}

	TEST_METHOD(ImportHeightmapFromFile_ResamplesToFitWhenAsked)
	{
		const FString File = ExportHeightRamp(TEXT("Resample.png"));
		// An 8x8-vertex landscape far from the fixture, so the 15x15 file does not fit.
		ALandscape* Small = CreateLandscapeThroughSubsystem(FVector(100000.0, 0.0, 0.0), FVector(100.0), FIntPoint(1, 1), 1, 7, nullptr);
		ASSERT_THAT(IsNotNull(Small));

		ExpectRaised([this, Small, &File] { Subsystem->ImportHeightmapFromFile(Small, TEXT("Layer"), File, false, false); }, TEXT("is 15x15 but the loaded components are 8x8 vertices"));
		ExpectNotRaised([this, Small, &File] { Subsystem->ImportHeightmapFromFile(Small, TEXT("Layer"), File, true, false); });

		// 14 quads resampled to 7 put every other source vertex on a destination vertex, so the ramp rises 200 cm per vertex.
		const TArray<double> Expected = MakeHeights(FIntPoint(8, 8), [](int32 X, int32) { return X * 200.0; });
		const TArray<double> Heights = GetValue<TArray<double>>([this, Small] { return Subsystem->GetHeightmapData(Small, TEXT("Layer")); });
		AssertNearlyEqualArrays(Expected, Heights, 0.01, TEXT("Heights resampled from 15x15 to 8x8"));
	}

	TEST_METHOD(ImportHeightmapFromFile_IsUndoable)
	{
		const FString File = ExportHeightRamp(TEXT("Undo.png"));
		CreateEditLayer(TEXT("Detail"), nullptr, INDEX_NONE);
		ExpectNotRaised([this, &File] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Detail"), File, false, false); });

		GEditor->UndoTransaction();
		const TArray<double> Heights = GetHeightmapData(TEXT("Detail"));
		ASSERT_THAT(IsTrue(Algo::AllOf(Heights, [](double Height) { return FMath::IsNearlyEqual(Height, 0.0, 0.01); }), TEXT("Undo restores the flat edit layer.")));
	}

	TEST_METHOD(ImportHeightmapFromFile_RaisesForMissingFileUnknownExtensionAndLockedLayer)
	{
		ExpectRaised([this] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Layer"), TestFilePath(TEXT("Missing.png")), false, false); }, TEXT("does not exist"));
		ExpectRaised([this] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Layer"), TestFilePath(TEXT("Layer.txt")), false, false); }, TEXT("has no heightmap file format"));

		const FString File = ExportHeightRamp(TEXT("Locked.png"));
		SetEditLayerLocked(TEXT("Layer"), true);
		ExpectRaised([this, &File] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Layer"), File, false, false); }, TEXT("edit layer 'Layer' is locked"));
	}

	TEST_METHOD(ImportHeightmapFromFile_ReadsTileSetFromPattern)
	{
		// One exported file named as tile 0,0 is a one-tile set, which exercises the pattern path without a World Partition landscape.
		ExportHeightRamp(TEXT("Tiles_x0_y0.png"));
		CreateEditLayer(TEXT("Detail"), nullptr, INDEX_NONE);
		ExpectNotRaised([this] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Detail"), TestFilePath(TEXT("Tiles_x<x>_y<y>.png")), false, false); });
		AssertNearlyEqualArrays(MakeHeightRamp(), GetHeightmapData(TEXT("Detail")), 0.01, TEXT("Heights imported from a tile pattern"));

		ExpectRaised([this] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Detail"), TestFilePath(TEXT("Missing_x<x>_y<y>.png")), false, false); },
			TEXT("a tile set is named with <x> and <y>"));
	}

	TEST_METHOD(ImportHeightmapFromFile_ReadsRewrittenFileWithinOneFrame)
	{
		// The editor caches decoded landscape images per path until the directory watcher ticks, so a script that reuses one file name
		// within a frame must still get the file it just wrote.
		const FString File = ExportHeightRamp(TEXT("Reused.png"));
		CreateEditLayer(TEXT("Detail"), nullptr, INDEX_NONE);
		ExpectNotRaised([this, &File] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Detail"), File, false, false); });

		TArray<double> Flat;
		Flat.Init(300.0, 15 * 15);
		ExpectNotRaised([this, &Flat] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), Flat); });
		ExpectNotRaised([this, &File] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Layer"), File, true); });
		ExpectNotRaised([this, &File] { Subsystem->ImportHeightmapFromFile(Landscape, TEXT("Detail"), File, false, false); });
		AssertNearlyEqualArrays(Flat, GetHeightmapData(TEXT("Detail")), 0.01, TEXT("Heights imported from the rewritten file"));
	}

	TEST_METHOD(ImportWeightmapFromFile_RoundTripsThroughExport)
	{
		AddUnblendedTargetLayer(TEXT("Grass"));
		const TArray<float> Weights = MakeWeightRamp();
		ExpectNotRaised([this, &Weights] { Subsystem->SetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass"), Weights); });
		const FString File = TestFilePath(TEXT("GrassRoundTrip.png"));
		ExpectNotRaised([this, &File] { Subsystem->ExportWeightmapToFile(Landscape, TEXT("Layer"), TEXT("Grass"), File, true); });

		CreateEditLayer(TEXT("Detail"), nullptr, INDEX_NONE);
		ExpectNotRaised([this, &File] { Subsystem->ImportWeightmapFromFile(Landscape, TEXT("Detail"), TEXT("Grass"), File, false, false); });
		const TArray<float> ReadBack = GetValue<TArray<float>>([this] { return Subsystem->GetWeightmapData(Landscape, TEXT("Detail"), TEXT("Grass")); });
		AssertNearlyEqualArrays(Weights, ReadBack, 0.5f / 255.0f, TEXT("Weights imported from the exported file"));
	}

	TEST_METHOD(ImportWeightmapFromFile_RaisesForTargetLayerWithoutLayerInfo)
	{
		AddTargetLayer(TEXT("Grass"), nullptr);
		const FString File = ExportHeightRamp(TEXT("AnyFile.png"));
		ExpectRaised([this, &File] { Subsystem->ImportWeightmapFromFile(Landscape, TEXT("Layer"), TEXT("Grass"), File, false, false); }, TEXT("target layer 'Grass' has no layer info"));
	}

	TEST_METHOD(ExportWeightmapToFile_WritesTargetLayerWeights)
	{
		AddTargetLayer(TEXT("Grass"), CreateTransientLayerInfo(TEXT("Grass")));
		const FString File = TestFilePath(TEXT("Grass.png"));
		ExpectNotRaised([this, &File] { Subsystem->ExportWeightmapToFile(Landscape, TEXT("Layer"), TEXT("Grass"), File, true); });
		ASSERT_THAT(IsTrue(IFileManager::Get().FileExists(*File)));
	}

	TEST_METHOD(ExportWeightmapToFile_RaisesForTargetLayerWithoutLayerInfo)
	{
		AddTargetLayer(TEXT("Grass"), nullptr);
		ExpectRaised([this] { Subsystem->ExportWeightmapToFile(Landscape, TEXT("Layer"), TEXT("Grass"), TestFilePath(TEXT("Grass.png")), true); },
			TEXT("target layer 'Grass' has no layer info"));
	}

	TEST_METHOD(GetHeightmapData_ReadsFlatNewLandscapeAtActorHeight)
	{
		const TArray<double> Heights = GetHeightmapData(TEXT("Layer"));
		ASSERT_THAT(AreEqual(15 * 15, Heights.Num()));
		ASSERT_THAT(IsTrue(Algo::AllOf(Heights, [](double Height) { return FMath::IsNearlyEqual(Height, 0.0, 0.01); }), TEXT("A new landscape is flat at the actor's Z.")));
	}

	TEST_METHOD(SetHeightmapData_RoundTripsThroughGetHeightmapData)
	{
		const TArray<double> Ramp = MakeHeightRamp();
		ExpectNotRaised([this, &Ramp] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), Ramp); });
		AssertNearlyEqualArrays(Ramp, GetHeightmapData(TEXT("Layer")), 0.01, TEXT("Heights read back from the edit layer"));
	}

	TEST_METHOD(SetHeightmapData_IsUndoable)
	{
		ExpectNotRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), MakeHeightRamp()); });
		GEditor->UndoTransaction();
		const TArray<double> Heights = GetHeightmapData(TEXT("Layer"));
		ASSERT_THAT(IsTrue(Algo::AllOf(Heights, [](double Height) { return FMath::IsNearlyEqual(Height, 0.0, 0.01); }), TEXT("Undo restores the flat landscape.")));
	}

	TEST_METHOD(GetHeightmapData_ReadsMergedResultAfterWrites)
	{
		// A second edit layer adds 100 cm everywhere, so the merged result differs from both layers.
		ExpectNotRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), MakeHeightRamp()); });
		CreateEditLayer(TEXT("Detail"), nullptr, INDEX_NONE);
		TArray<double> Offset;
		Offset.Init(100.0, 15 * 15);
		ExpectNotRaised([this, &Offset] { Subsystem->SetHeightmapData(Landscape, TEXT("Detail"), Offset); });

		// Nothing ticks between the writes and the read, so the read itself has to run the pending merge.
		ASSERT_THAT(IsFalse(Landscape->IsUpToDate(), TEXT("The writes should leave a merge pending.")));
		const TArray<double> Expected = MakeHeights(FIntPoint(15, 15), [](int32 X, int32) { return X * 100.0 + 100.0; });
		AssertNearlyEqualArrays(Expected, GetHeightmapData(NAME_None), 0.01, TEXT("Merged heights"));
		ASSERT_THAT(IsTrue(Landscape->IsUpToDate()));
	}

	TEST_METHOD(GetHeightmapData_ReadsMergedResultInsideTransaction)
	{
		// Scripted editors run a whole script in one transaction, and the engine defers landscape client updates (collision, navigation,
		// foliage) while one is open. The merged textures are still resolved, so the read must not wait for those.
		const FScopedTransaction Transaction(INVTEXT("Script"));
		ExpectNotRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), MakeHeightRamp()); });
		AssertNearlyEqualArrays(MakeHeightRamp(), GetHeightmapData(NAME_None), 0.01, TEXT("Merged heights inside a transaction"));
	}

	TEST_METHOD(SetHeightmapData_RaisesForWrongSizeAndNaN)
	{
		ExpectRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), { 1.0, 2.0, 3.0 }); }, TEXT("Heights has 3 values but the loaded components are 15x15 vertices"));

		// The clamp in the conversion would store NaN as the maximum height.
		TArray<double> Heights = MakeHeightRamp();
		Heights[7] = std::numeric_limits<double>::quiet_NaN();
		ExpectRaised([this, &Heights] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), Heights); }, TEXT("Heights has NaN at index 7"));
	}

	TEST_METHOD(SetHeightmapData_RaisesForLockedEditLayer)
	{
		SetEditLayerLocked(TEXT("Layer"), true);
		ExpectRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), MakeHeightRamp()); }, TEXT("edit layer 'Layer' is locked"));
	}

	TEST_METHOD(SetHeightmapData_RaisesForTiltedLandscapeAndZeroZScale)
	{
		Landscape->SetActorRotation(FRotator(10.0, 0.0, 0.0));
		ExpectRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), MakeHeightRamp()); }, TEXT("is tilted"));
		ExpectRaised([this] { Subsystem->GetHeightmapData(Landscape, TEXT("Layer")); }, TEXT("is tilted"));

		Landscape->SetActorRotation(FRotator::ZeroRotator);
		Landscape->SetActorScale3D(FVector(100.0, 100.0, 0.0));
		ExpectRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), MakeHeightRamp()); }, TEXT("has a zero Z scale"));
		ExpectRaised([this] { Subsystem->GetHeightmapData(Landscape, TEXT("Layer")); }, TEXT("has a zero Z scale"));
	}

	TEST_METHOD(SetHeightmapData_RaisesForComputedEditLayer)
	{
		// A splines layer keeps textures of its own, so it can be read, but no tool paints it: its content comes from the splines.
		CreateEditLayer(TEXT("Splines"), ULandscapeEditLayerSplines::StaticClass(), INDEX_NONE);
		ExpectRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Splines"), MakeHeightRamp()); }, TEXT("is computed and can't be written"));
		ExpectNotRaised([this] { Subsystem->GetHeightmapData(Landscape, TEXT("Splines")); });
	}

	TEST_METHOD(SetHeightmapData_ConvertsWorldHeightsThroughActorZAndZScale)
	{
		// At Z scale 200 the storable step is 200 / 128 = 1.5625 cm, which divides the ramp's 100 cm, so the round trip is exact.
		ALandscape* Raised = CreateLandscapeThroughSubsystem(FVector(100000.0, 0.0, 5000.0), FVector(100.0, 100.0, 200.0), FIntPoint(1, 1), 1, 7, nullptr);
		ASSERT_THAT(IsNotNull(Raised));
		const TArray<double> Flat = GetValue<TArray<double>>([this, Raised] { return Subsystem->GetHeightmapData(Raised, TEXT("Layer")); });
		ASSERT_THAT(IsTrue(Algo::AllOf(Flat, [](double Height) { return FMath::IsNearlyEqual(Height, 5000.0, 0.01); }), TEXT("A new landscape is flat at the actor's Z.")));

		const TArray<double> Heights = MakeHeights(FIntPoint(8, 8), [](int32 X, int32) { return 5000.0 + X * 100.0; });
		ExpectNotRaised([this, Raised, &Heights] { Subsystem->SetHeightmapData(Raised, TEXT("Layer"), Heights); });
		AssertNearlyEqualArrays(Heights, GetValue<TArray<double>>([this, Raised] { return Subsystem->GetHeightmapData(Raised, TEXT("Layer")); }), 0.01,
			TEXT("Heights on a raised landscape with Z scale 200"));

		// The stored value the write produced: 100 cm is 64 steps of 1.5625 cm above the mid value, so the scale went into the conversion.
		TArray<uint16> Stored;
		Stored.AddZeroed(8 * 8);
		FLandscapeEditDataInterface LandscapeEdit(Raised->GetLandscapeInfo(), Raised->GetEditLayerConst(FName(TEXT("Layer")))->GetGuid());
		LandscapeEdit.GetHeightDataFast(0, 0, 7, 7, Stored.GetData(), /*Stride = */0);
		ASSERT_THAT(AreEqual(32768, static_cast<int32>(Stored[0])));
		ASSERT_THAT(AreEqual(32768 + 64, static_cast<int32>(Stored[1])));
	}

	TEST_METHOD(SetWeightmapData_RoundTripsThroughGetWeightmapData)
	{
		// A target layer that does not weight-blend keeps its weights in the merged result, so that can be checked against the same values.
		AddUnblendedTargetLayer(TEXT("Grass"));
		const TArray<float> Weights = MakeWeightRamp();
		ExpectNotRaised([this, &Weights] { Subsystem->SetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass"), Weights); });

		const TArray<float> ReadBack = GetValue<TArray<float>>([this] { return Subsystem->GetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass")); });
		AssertNearlyEqualArrays(Weights, ReadBack, 0.5f / 255.0f, TEXT("Weights read back from the edit layer"));

		const TArray<float> Merged = GetValue<TArray<float>>([this] { return Subsystem->GetWeightmapData(Landscape, NAME_None, TEXT("Grass")); });
		AssertNearlyEqualArrays(Weights, Merged, 0.5f / 255.0f, TEXT("Merged weights"));
	}

	TEST_METHOD(SetWeightmapData_IsUndoable)
	{
		AddUnblendedTargetLayer(TEXT("Grass"));

		TArray<float> Weights;
		Weights.Init(1.0f, 15 * 15);
		ExpectNotRaised([this, &Weights] { Subsystem->SetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass"), Weights); });
		GEditor->UndoTransaction();

		const TArray<float> ReadBack = GetValue<TArray<float>>([this] { return Subsystem->GetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass")); });
		ASSERT_THAT(IsTrue(Algo::AllOf(ReadBack, [](float Weight) { return Weight == 0.0f; }), TEXT("Undo clears the written weights.")));
	}

	TEST_METHOD(SetWeightmapData_RaisesForTargetLayerWithoutLayerInfoAndForWrongSize)
	{
		AddTargetLayer(TEXT("Grass"), nullptr);
		ExpectRaised([this] { Subsystem->SetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass"), { 1.0f }); }, TEXT("target layer 'Grass' has no layer info"));
		ExpectRaised([this] { Subsystem->GetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass")); }, TEXT("target layer 'Grass' has no layer info"));

		ExpectNotRaised([this] { Subsystem->SetTargetLayerInfo(Landscape, TEXT("Grass"), CreateTransientLayerInfo(TEXT("Grass"))); });
		ExpectRaised([this] { Subsystem->SetWeightmapData(Landscape, TEXT("Layer"), TEXT("Grass"), { 1.0f }); }, TEXT("Weights has 1 values"));
	}

	/**
	 * Runs Call with a script frame on the stack and checks it raised a script error containing ExpectedSubstring.
	 * Returns whether it did, so a caller that can't continue after a failure can stop with ASSERT_THAT.
	 */
	bool ExpectRaised(TFunction<void()>&& Call, const TCHAR* ExpectedSubstring, const TCHAR* Context = nullptr)
	{
		const FString RaisedError = Capture(MoveTemp(Call));
		return Assert.IsTrue(RaisedError.Contains(ExpectedSubstring),
			FString::Printf(TEXT("%s%sExpected a script error containing \"%s\", got \"%s\"."),
				Context ? Context : TEXT(""), Context ? TEXT(": ") : TEXT(""), ExpectedSubstring, *RaisedError));
	}

	/** Runs Call with a script frame on the stack and checks it raised no script error. Returns whether it raised none. */
	bool ExpectNotRaised(TFunction<void()>&& Call, const TCHAR* Context = nullptr)
	{
		const FString RaisedError = Capture(MoveTemp(Call));
		return Assert.IsTrue(RaisedError.IsEmpty(),
			FString::Printf(TEXT("%s%sExpected no script error, got \"%s\"."),
				Context ? Context : TEXT(""), Context ? TEXT(": ") : TEXT(""), *RaisedError));
	}

	/** Reads the edit layer names from ALandscape directly, not through the subsystem, so assertions don't depend on the code under test. */
	TArray<FName> GetEditLayerNames() const
	{
		TArray<FName> Names;
		for (const ULandscapeEditLayerBase* EditLayer : Landscape->GetEditLayersConst())
		{
			Names.Add(EditLayer->GetName());
		}
		return Names;
	}

	/** Runs Call with a script frame on the stack and returns the script errors it raised, or an empty string. */
	FString Capture(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture ScriptExceptionCapture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return ScriptExceptionCapture.GetCapturedMessage();
	}

	/** Runs a getter that must not raise and returns its value. */
	template<typename ValueType>
	ValueType GetValue(TFunction<ValueType()>&& Getter)
	{
		ValueType Value = ValueType();
		if (!ExpectNotRaised([&Value, &Getter] { Value = Getter(); }))
		{
			return ValueType();
		}
		return Value;
	}

	TSubclassOf<ULandscapeEditLayerBase> GetEditLayerType(FName EditLayerName)
	{
		return GetValue<TSubclassOf<ULandscapeEditLayerBase>>([this, EditLayerName]
			{
				return Subsystem->GetEditLayerType(Landscape, EditLayerName);
			});
	}

	bool IsEditLayerVisible(FName EditLayerName)
	{
		return GetValue<bool>([this, EditLayerName] { return Subsystem->IsEditLayerVisible(Landscape, EditLayerName); });
	}

	bool IsEditLayerLocked(FName EditLayerName)
	{
		return GetValue<bool>([this, EditLayerName] { return Subsystem->IsEditLayerLocked(Landscape, EditLayerName); });
	}

	float GetEditLayerHeightmapAlpha(FName EditLayerName)
	{
		return GetValue<float>([this, EditLayerName] { return Subsystem->GetEditLayerHeightmapAlpha(Landscape, EditLayerName); });
	}

	float GetEditLayerWeightmapAlpha(FName EditLayerName)
	{
		return GetValue<float>([this, EditLayerName] { return Subsystem->GetEditLayerWeightmapAlpha(Landscape, EditLayerName); });
	}

	FName GetActiveEditLayer()
	{
		return GetValue<FName>([this] { return Subsystem->GetActiveEditLayer(Landscape); });
	}

	// Success-path helpers: each checks the call raised nothing and reports whether it did (CreateEditLayer returns None on
	// failure). Raise paths call the subsystem inline in ExpectRaised.

	FName CreateEditLayer(FName EditLayerName, UClass* EditLayerType, int32 EditLayerStackIndex)
	{
		FName CreatedName;
		if (!ExpectNotRaised([this, EditLayerName, EditLayerType, EditLayerStackIndex, &CreatedName]
			{
				CreatedName = Subsystem->CreateEditLayer(Landscape, EditLayerName, EditLayerType, EditLayerStackIndex);
			}))
		{
			return NAME_None;
		}
		return CreatedName;
	}

	bool RenameEditLayer(FName EditLayerName, FName NewEditLayerName)
	{
		return ExpectNotRaised([this, EditLayerName, NewEditLayerName] { Subsystem->RenameEditLayer(Landscape, EditLayerName, NewEditLayerName); });
	}

	bool DeleteEditLayer(FName EditLayerName)
	{
		return ExpectNotRaised([this, EditLayerName] { Subsystem->DeleteEditLayer(Landscape, EditLayerName); });
	}

	bool MoveEditLayer(FName EditLayerName, int32 NewEditLayerStackIndex)
	{
		return ExpectNotRaised([this, EditLayerName, NewEditLayerStackIndex]
			{
				Subsystem->MoveEditLayer(Landscape, EditLayerName, NewEditLayerStackIndex);
			});
	}

	bool SetEditLayerVisible(FName EditLayerName, bool bVisible)
	{
		return ExpectNotRaised([this, EditLayerName, bVisible] { Subsystem->SetEditLayerVisible(Landscape, EditLayerName, bVisible); });
	}

	bool SetEditLayerLocked(FName EditLayerName, bool bLocked)
	{
		return ExpectNotRaised([this, EditLayerName, bLocked] { Subsystem->SetEditLayerLocked(Landscape, EditLayerName, bLocked); });
	}

	bool SetEditLayerHeightmapAlpha(FName EditLayerName, float Alpha)
	{
		return ExpectNotRaised([this, EditLayerName, Alpha] { Subsystem->SetEditLayerHeightmapAlpha(Landscape, EditLayerName, Alpha); });
	}

	bool SetEditLayerWeightmapAlpha(FName EditLayerName, float Alpha)
	{
		return ExpectNotRaised([this, EditLayerName, Alpha] { Subsystem->SetEditLayerWeightmapAlpha(Landscape, EditLayerName, Alpha); });
	}

	bool SetActiveEditLayer(FName EditLayerName)
	{
		return ExpectNotRaised([this, EditLayerName] { Subsystem->SetActiveEditLayer(Landscape, EditLayerName); });
	}

	/**
	 * Whether Landscape mode is editing the test landscape and every entry of its target list was built for the named edit layer.
	 * Each FLandscapeTargetListInfo stores the selected edit layer index from when the list was last rebuilt.
	 */
	bool IsLandscapeModeTargetListOnEditLayer(FName EditLayerName) const
	{
		const FEdModeLandscape* LandscapeEdMode =
			static_cast<const FEdModeLandscape*>(GLevelEditorModeTools().GetActiveMode(FBuiltinEditorModes::EM_Landscape));
		if (LandscapeEdMode == nullptr || LandscapeEdMode->GetLandscape() != Landscape || LandscapeEdMode->GetTargetList().IsEmpty())
		{
			return false;
		}

		const int32 EditLayerIndex = Landscape->GetLayerIndex(EditLayerName);
		return EditLayerIndex != INDEX_NONE
			&& Algo::AllOf(LandscapeEdMode->GetTargetList(), [EditLayerIndex](const TSharedRef<FLandscapeTargetListInfo>& Target)
				{
					return Target->LayerIndex == EditLayerIndex;
				});
	}

	/** Leaves Landscape mode, as a Python script running with the mode closed would find the editor. Returns whether it is closed. */
	static bool CloseLandscapeMode()
	{
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(FBuiltinEditorModes::EM_Default);
		return EditorModeTools.GetActiveMode(FBuiltinEditorModes::EM_Landscape) == nullptr;
	}

	/** Content folder the layer-info tests create assets in. Nothing is saved, so the packages only ever exist in memory. */
	const FString TestAssetFolder = TEXT("/Game/LandscapeEditorSubsystemTests");

	/** Path of a scratch file under the automation transient folder; the folder is deleted after each test. */
	FString TestFilePath(const TCHAR* Filename) const
	{
		return FPaths::AutomationTransientDir() / TEXT("LandscapeEditorSubsystem") / Filename;
	}

	/** Reads the target layer names from ALandscape directly, not through the subsystem, so assertions don't depend on the code under test. */
	static TArray<FName> GetTargetLayerNamesOf(const ALandscape* InLandscape)
	{
		TArray<FName> Names;
		InLandscape->GetTargetLayers().GenerateKeyArray(Names);
		return Names;
	}

	/** A transient material whose only expressions sample the given landscape layers, so it declares exactly those target layers. */
	static UMaterial* CreateMaterialWithTargetLayers(const TArray<FName>& PaintLayerNames)
	{
		UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		for (const FName PaintLayerName : PaintLayerNames)
		{
			UMaterialExpressionLandscapeLayerWeight* Expression = NewObject<UMaterialExpressionLandscapeLayerWeight>(Material);
			Expression->ParameterName = PaintLayerName;
			Material->GetExpressionCollection().AddExpression(Expression);
		}
		Material->UpdateCachedExpressionData();
		return Material;
	}

	/** A transient layer info for PaintLayerName; the subsystem's own CreateTargetLayerInfo creates real packages and has its own tests. */
	static ULandscapeLayerInfoObject* CreateTransientLayerInfo(FName PaintLayerName)
	{
		ULandscapeLayerInfoObject* LayerInfo = NewObject<ULandscapeLayerInfoObject>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		LayerInfo->SetLayerName(PaintLayerName, /*bInModify = */false);
		return LayerInfo;
	}

	/** Lets the garbage collector in AFTER_EACH reclaim an asset created by CreateTargetLayerInfo, so a later test can create the same one. */
	static void DiscardCreatedLayerInfo(ULandscapeLayerInfoObject* LayerInfo)
	{
		if (LayerInfo == nullptr)
		{
			return;
		}
		UPackage* Package = LayerInfo->GetPackage();
		LayerInfo->ClearFlags(RF_Public | RF_Standalone);
		LayerInfo->MarkAsGarbage();
		Package->ClearFlags(RF_Public | RF_Standalone);
		Package->MarkAsGarbage();
	}

	ALandscape* CreateLandscapeThroughSubsystem(FVector Location, FVector Scale, FIntPoint ComponentCount, int32 SectionsPerComponent, int32 QuadsPerSection, UMaterialInterface* Material)
	{
		ALandscape* Created = nullptr;
		if (!ExpectNotRaised([this, Location, Scale, ComponentCount, SectionsPerComponent, QuadsPerSection, Material, &Created]
			{
				Created = Subsystem->CreateLandscape(Location, FRotator::ZeroRotator, Scale, ComponentCount, SectionsPerComponent, QuadsPerSection, Material, 2);
			}))
		{
			return nullptr;
		}
		return Created;
	}

	bool AddTargetLayer(FName PaintLayerName, ULandscapeLayerInfoObject* LayerInfo)
	{
		return ExpectNotRaised([this, PaintLayerName, LayerInfo] { Subsystem->AddTargetLayer(Landscape, PaintLayerName, LayerInfo); });
	}

	/** Adds PaintLayerName with a transient layer info that does not weight-blend, so the merged result holds its weights as written. */
	void AddUnblendedTargetLayer(FName PaintLayerName)
	{
		ULandscapeLayerInfoObject* LayerInfo = CreateTransientLayerInfo(PaintLayerName);
		LayerInfo->SetBlendMethod(ELandscapeTargetLayerBlendMethod::None, /*bInModify = */false);
		AddTargetLayer(PaintLayerName, LayerInfo);
	}

	TArray<double> GetHeightmapData(FName EditLayerName)
	{
		return GetValue<TArray<double>>([this, EditLayerName] { return Subsystem->GetHeightmapData(Landscape, EditLayerName); });
	}

	/** Writes the height ramp to the fixture's base edit layer and exports it; returns the file path. */
	FString ExportHeightRamp(const TCHAR* Filename)
	{
		ExpectNotRaised([this] { Subsystem->SetHeightmapData(Landscape, TEXT("Layer"), MakeHeightRamp()); });
		const FString File = TestFilePath(Filename);
		ExpectNotRaised([this, &File] { Subsystem->ExportHeightmapToFile(Landscape, TEXT("Layer"), File, true); });
		return File;
	}

	/** Heights for a Resolution.X by Resolution.Y vertex grid, HeightAt(X, Y) per vertex, in the row-major order the subsystem's arrays use. */
	static TArray<double> MakeHeights(FIntPoint Resolution, TFunctionRef<double(int32 X, int32 Y)> HeightAt)
	{
		TArray<double> Heights;
		Heights.Reserve(Resolution.X * Resolution.Y);
		for (int32 Y = 0; Y < Resolution.Y; ++Y)
		{
			for (int32 X = 0; X < Resolution.X; ++X)
			{
				Heights.Add(HeightAt(X, Y));
			}
		}
		return Heights;
	}

	/** Heights for the 15x15 fixture rising 100 cm per vertex along X: whole multiples of the storable step (Scale.Z / 128 cm), so a round trip is exact. */
	static TArray<double> MakeHeightRamp()
	{
		return MakeHeights(FIntPoint(15, 15), [](int32 X, int32) { return X * 100.0; });
	}

	/** Weights for the 15x15 fixture rising one 1/255 step per vertex, so a round trip checks distinct stored values. */
	static TArray<float> MakeWeightRamp()
	{
		TArray<float> Weights;
		Weights.Reserve(15 * 15);
		for (int32 Index = 0; Index < 15 * 15; ++Index)
		{
			Weights.Add((Index % 256) / 255.0f);
		}
		return Weights;
	}

	template <typename T>
	void AssertNearlyEqualArrays(const TArray<T>& Expected, const TArray<T>& Actual, T Tolerance, const TCHAR* What)
	{
		if (Expected.Num() != Actual.Num())
		{
			Assert.Fail(FString::Printf(TEXT("%s: expected %d values, got %d."), What, Expected.Num(), Actual.Num()));
			return;
		}
		for (int32 Index = 0; Index < Expected.Num(); ++Index)
		{
			if (!FMath::IsNearlyEqual(Expected[Index], Actual[Index], Tolerance))
			{
				Assert.Fail(FString::Printf(TEXT("%s: value %d is %f, expected %f."), What, Index, Actual[Index], Expected[Index]));
				return;
			}
		}
	}

	/** Gives every component a full-weight allocation of LayerInfo on every edit layer, through the data interface the paint tools use. */
	void FillTargetLayerOnEveryEditLayer(ULandscapeLayerInfoObject* LayerInfo)
	{
		ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
		Landscape->ForEachEditLayerConst([LandscapeInfo, LayerInfo](const ULandscapeEditLayerBase* EditLayer)
		{
			FLandscapeEditDataInterface LandscapeEdit(LandscapeInfo, EditLayer->GetGuid());
			for (const TPair<FIntPoint, ULandscapeComponent*>& Component : LandscapeInfo->XYtoComponentMap)
			{
				Component.Value->FillLayer(LayerInfo, LandscapeEdit);
			}
			return true;
		});
	}

	/** Number of edit layers in which at least one component still has a weightmap allocation for LayerInfo. */
	int32 CountEditLayersUsingLayerInfo(const ULandscapeLayerInfoObject* LayerInfo)
	{
		const ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
		int32 Count = 0;
		Landscape->ForEachEditLayerConst([LandscapeInfo, LayerInfo, &Count](const ULandscapeEditLayerBase* EditLayer)
		{
			for (const TPair<FIntPoint, ULandscapeComponent*>& Component : LandscapeInfo->XYtoComponentMap)
			{
				const TArray<FWeightmapLayerAllocationInfo>& Allocations = Component.Value->GetWeightmapLayerAllocations(EditLayer->GetGuid());
				if (Allocations.ContainsByPredicate([LayerInfo](const FWeightmapLayerAllocationInfo& Allocation) { return Allocation.LayerInfo == LayerInfo; }))
				{
					++Count;
					break;
				}
			}
			return true;
		});
		return Count;
	}

	/** Creates a small 2x2-component landscape through the New Landscape panel, as a user would. Leaves Landscape mode open. */
	static ALandscape* CreateLandscape()
	{
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		EditorModeTools.ActivateMode(FBuiltinEditorModes::EM_Landscape);
		FEdModeLandscape* LandscapeEdMode = static_cast<FEdModeLandscape*>(EditorModeTools.GetActiveMode(FBuiltinEditorModes::EM_Landscape));
		if (LandscapeEdMode == nullptr)
		{
			return nullptr;
		}

		LandscapeEdMode->UISettings->NewLandscape_QuadsPerSection = 7;
		LandscapeEdMode->UISettings->NewLandscape_SectionsPerComponent = 1;
		LandscapeEdMode->UISettings->NewLandscape_ComponentCount = FIntPoint(2, 2);
		LandscapeEdMode->UISettings->NewLandscape_ClampSize();
		LandscapeEdMode->UISettings->NewLandscape_Material = GetDefault<ULandscapeSettings>()->GetDefaultLandscapeMaterial().LoadSynchronous();

		const TSharedRef<FLandscapeEditorDetailCustomization_NewLandscape> NewLandscape =
			MakeShared<FLandscapeEditorDetailCustomization_NewLandscape>();
		NewLandscape->OnCreateButtonClicked();
		return LandscapeEdMode->GetLandscape();
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
