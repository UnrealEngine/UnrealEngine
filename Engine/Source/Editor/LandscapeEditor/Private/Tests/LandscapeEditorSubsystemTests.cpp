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
#include "Landscape.h"
#include "LandscapeEdMode.h"
#include "LandscapeEditLayer.h"
#include "LandscapeEditorDetailCustomization_NewLandscape.h"
#include "LandscapeEditorObject.h"
#include "LandscapeEditorSubsystem.h"
#include "LandscapeSettings.h"
#include "Tests/AutomationEditorCommon.h"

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

		FindPythonCallable(GET_FUNCTION_NAME_STRING_CHECKED(ULandscapeEditorSubsystem, GetLandscapes));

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
