// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintDslDomain.h"
#include "BlueprintDslTestFixture.h"
#include "BlueprintDslToolset.h"
#include "BlueprintToolset.h"

#include "Algo/Count.h"
#include "Components/SceneComponent.h"
#include "Curves/CurveFloat.h"
#include "Engine/LevelScriptBlueprint.h"
#include "GameFramework/Pawn.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GraphDsl/GraphDslService.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

// Unity builds concatenate files; scoping keeps these using-directives out of later files.
namespace BlueprintDslDiffTestScope
{

using namespace BlueprintDslTest;

namespace
{
	const TCHAR* const HelloDsl = TEXT("(event DoThing\n\t(KismetSystemLibrary.PrintString \"hello\"))\n");
	const TCHAR* const GoodbyeDsl = TEXT("(event DoThing\n\t(KismetSystemLibrary.PrintString \"goodbye\"))\n");

	// DiffString prints only the lines that differ, each led by "+ [", "- [" or "~ [".
	int32 CountChanges(const FString& Diff)
	{
		TArray<FString> Lines;
		Diff.ParseIntoArrayLines(Lines);
		return Algo::CountIf(Lines, [](const FString& Line)
		{
			return Line.StartsWith(TEXT("+ [")) || Line.StartsWith(TEXT("- [")) || Line.StartsWith(TEXT("~ ["));
		});
	}

	AActor* DefaultsOf(UBlueprint* Blueprint)
	{
		return Blueprint->GeneratedClass ? Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
	}
}

BEGIN_DEFINE_SPEC(FBlueprintDslDiffSpec, "AIAssistant.Toolsets.BlueprintToolsets.BlueprintDslToolset.Diff", BlueprintDslTest::SpecFlags)
	FTempBlueprints Temp;
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> Errors;

	UBlueprint* Make(const TCHAR* Name) { return Temp.Make(TEXT("GraphDslDiff"), Name); }

	UBlueprint* MakePawn(const TCHAR* Name)
	{
		Temp.Assets.Add(MakeUnique<UE::GraphDsl::TestKit::TGraphDslAssetFixture<UBlueprint>>(
			*FString::Printf(TEXT("/Temp/GraphDslDiff_%s"), Name), Name,
			[this](UPackage* Package, const TCHAR* AssetName)
			{
				Package->ClearFlags(RF_Transient);
				const FName Unique = MakeUniqueObjectName(Package, UBlueprint::StaticClass(), FName(AssetName));
				UBlueprint* Created = FKismetEditorUtilities::CreateBlueprint(
					APawn::StaticClass(), Package, Unique, BPTYPE_Normal,
					UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
				Temp.Fixtures.Fixtures.Add(Created);
				return Created;
			}));
		UBlueprint* Blueprint = Temp.Assets.Last()->Asset;
		ClearEventGraphs(*Blueprint);
		return Blueprint;
	}

	FString Diff(const FString& OldPath, const FString& NewPath)
	{
		FString Result;
		Errors->CaptureErrorsIn([this, &Result, &OldPath, &NewPath]()
		{
			Result = UBlueprintDslToolset::Diff(OldPath, NewPath);
		});
		return Result;
	}

	FString FindReferences(const FString& AssetPath, const FString& Query)
	{
		FString Result;
		Errors->CaptureErrorsIn([&Result, &AssetPath, &Query]()
		{
			Result = UBlueprintDslToolset::FindNodeReferences(AssetPath, Query);
		});
		return Result;
	}

	FString Diff(UBlueprint* Old, UBlueprint* New) { return Diff(Old->GetPathName(), New->GetPathName()); }

	FGraphDslReadResult Read(UBlueprint* Blueprint, const FString& Scope = FString())
	{
		FGraphDslReadResult Result;
		Errors->CaptureErrorsIn([this, &Result, Blueprint, &Scope]()
		{
			Result = UBlueprintDslToolset::Read(Blueprint->GetPathName(), Scope);
		});
		return Result;
	}

	void Write(UBlueprint* Blueprint, const FString& Dsl)
	{
		Errors->CaptureErrorsIn([this, Blueprint, &Dsl]()
		{
			UBlueprintDslToolset::Write(Blueprint->GetPathName(), Dsl);
		});
	}

	FString Edit(UBlueprint* Blueprint, const FString& Old, const FString& New, const FString& Revision, const FString& Scope)
	{
		FGraphDslTextReplacement Replacement;
		Replacement.OldString = Old;
		Replacement.NewString = New;
		Errors->CaptureErrorsIn([Blueprint, &Replacement, &Revision, &Scope]()
		{
			UBlueprintDslToolset::Edit(Blueprint->GetPathName(), { Replacement }, Revision, Scope);
		});
		return Read(Blueprint, Scope).Dsl;
	}

	// Adds a mesh component and compiles so the class defaults carry it.
	void AddMeshAndCompile(UBlueprint* Blueprint)
	{
		AddMeshComponent(*Blueprint, TEXT("DiffMesh"));
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
	}
END_DEFINE_SPEC(FBlueprintDslDiffSpec)

void FBlueprintDslDiffSpec::Define()
{
	BeforeEach([this]()
	{
		Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	AfterEach([this]()
	{
		TestEqualSensitive(TEXT("no unexpected tool error"), Errors->GetException(), FString());
		Errors.Reset();
		Temp.Release();
	});

	It(TEXT("is empty for two matching Blueprints"), [this]()
	{
		UBlueprint* Old = Make(TEXT("SameOld"));
		UBlueprint* New = Make(TEXT("SameNew"));
		Write(Old, HelloDsl);
		Write(New, HelloDsl);
		TestEqualSensitive(TEXT("diff"), Diff(Old, New), FString());
	});

	It(TEXT("shows a changed literal as the old and new line"), [this]()
	{
		UBlueprint* Old = Make(TEXT("LiteralOld"));
		UBlueprint* New = Make(TEXT("LiteralNew"));
		Write(Old, HelloDsl);
		Write(New, GoodbyeDsl);
		const FString Result = Diff(Old, New);
		TestTrue(TEXT("old line removed"), Result.Contains(TEXT("hello")));
		TestTrue(TEXT("new line added"), Result.Contains(TEXT("goodbye")));
		TestTrue(TEXT("graph named"), Result.Contains(TEXT("graph ") + UEdGraphSchema_K2::GN_EventGraph.ToString()));
		TestEqual(TEXT("exactly one line changed"), CountChanges(Result), 1);
	});

	It(TEXT("shows a changed class default"), [this]()
	{
		UBlueprint* Old = Make(TEXT("DefaultOld"));
		UBlueprint* New = Make(TEXT("DefaultNew"));
		AActor* Defaults = DefaultsOf(New);
		if (!TestNotNull(TEXT("new defaults"), Defaults))
		{
			return;
		}
		check(Defaults);
		Defaults->InitialLifeSpan = 7.f;
		const FString Result = Diff(Old, New);
		TestTrue(TEXT("property named"), Result.Contains(TEXT("initialLifeSpan")));
		TestEqual(TEXT("nothing else changed"), CountChanges(Result), 1);
	});

	It(TEXT("shows a component only one Blueprint has"), [this]()
	{
		UBlueprint* Old = Make(TEXT("ComponentOld"));
		UBlueprint* New = Make(TEXT("ComponentNew"));
		AddMeshAndCompile(New);
		TestTrue(TEXT("component added"), Diff(Old, New).Contains(TEXT("DiffMesh")));
	});

	It(TEXT("shows the class change and only the defaults a Pawn parent changes"), [this]()
	{
		UBlueprint* Old = Make(TEXT("ParentActor"));
		UBlueprint* New = MakePawn(TEXT("ParentPawn"));
		const FString Result = Diff(Old, New);
		TestTrue(*FString::Printf(TEXT("old parent in:\n%s"), *Result.Left(3000)), Result.Contains(TEXT("/Script/Engine.Actor")));
		TestTrue(TEXT("new parent"), Result.Contains(TEXT("/Script/Engine.Pawn")));
		TestTrue(TEXT("a pawn-only property is added"), Result.Contains(TEXT("autoPossessPlayer")));
		TestTrue(TEXT("a default the pawn changes"), Result.Contains(TEXT("bReplicates")));
		TestFalse(TEXT("a shared default stays out"), Result.Contains(TEXT("bCanBeDamaged")));
		TestFalse(TEXT("a shared default stays out"), Result.Contains(TEXT("bHidden")));
	});

	It(TEXT("shows a new function graph and an overridden component property"), [this]()
	{
		UBlueprint* Old = Make(TEXT("FunctionOld"));
		UBlueprint* New = Make(TEXT("FunctionNew"));
		AddMeshAndCompile(Old);
		AddMeshAndCompile(New);
		AddOwnFunction(*New, TEXT("DiffExtra"), TEXT("Test"));
		const USCS_Node* Node = New->SimpleConstructionScript ? New->SimpleConstructionScript->FindSCSNode(TEXT("DiffMesh")) : nullptr;
		USceneComponent* Template = Node ? Cast<USceneComponent>(Node->ComponentTemplate) : nullptr;
		if (!TestNotNull(TEXT("component template"), Template))
		{
			return;
		}
		check(Template);
		Template->bHiddenInGame = true;
		FKismetEditorUtilities::CompileBlueprint(New);

		const FString Result = Diff(Old, New);
		TestTrue(TEXT("function graph added"), Result.Contains(TEXT("DiffExtra")));
		TestTrue(*FString::Printf(TEXT("component property changed in:\n%s"), *Result), Result.Contains(TEXT("bHiddenInGame")));
		TestTrue(TEXT("new graph named"), Result.Contains(TEXT("graph DiffExtra")));
		TestFalse(TEXT("a graph that matches gets no section"), Result.Contains(TEXT("graph ") + UEdGraphSchema_K2::GN_EventGraph.ToString()));
	});

	It(TEXT("raises for an asset that is not a Blueprint"), [this]()
	{
		UBlueprint* Blueprint = Make(TEXT("NotBlueprintOther"));
		UE::GraphDsl::TestKit::TGraphDslAssetFixture<UCurveFloat> Curve(TEXT("/Temp/GraphDslDiff_NotBlueprint"));
		AddExpectedErrorPlain(TEXT("Not a Blueprint"));
		Diff(Curve.Path, Blueprint->GetPathName());
		const FString Message = Errors->GetException();
		TestTrue(FString::Printf(TEXT("refusal names the type (got: %s)"), *Message), Message.Contains(TEXT("Not a Blueprint")));
		Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	It(TEXT("raises for a Blueprint subclass and for a macro library instead of returning an empty diff"), [this]()
	{
		UBlueprint* Plain = Make(TEXT("RefusePlain"));
		UE::GraphDsl::TestKit::TGraphDslAssetFixture<ULevelScriptBlueprint> LevelScript(TEXT("/Temp/GraphDslDiff_LevelScript"));
		UE::GraphDsl::TestKit::TGraphDslAssetFixture<UBlueprint> MacroLibrary(TEXT("/Temp/GraphDslDiff_MacroLibrary"), TEXT("Macros"),
			[this](UPackage* Package, const TCHAR* AssetName)
			{
				Package->ClearFlags(RF_Transient);
				UBlueprint* Created = FKismetEditorUtilities::CreateBlueprint(
					UObject::StaticClass(), Package, FName(AssetName), BPTYPE_MacroLibrary,
					UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
				Temp.Fixtures.Fixtures.Add(Created);
				return Created;
			});

		AddExpectedErrorPlain(TEXT("assets are not supported"));
		Diff(LevelScript.Path, Plain->GetPathName());
		TestTrue(TEXT("a subclass on the old side is refused"), Errors->GetException().Contains(TEXT("assets are not supported")));
		Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();

		AddExpectedErrorPlain(TEXT("assets are not supported"));
		Diff(Plain->GetPathName(), LevelScript.Path);
		TestTrue(TEXT("a subclass on the new side is refused"), Errors->GetException().Contains(TEXT("assets are not supported")));
		Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();

		AddExpectedErrorPlain(TEXT("macro library"));
		Diff(Plain->GetPathName(), MacroLibrary.Path);
		TestTrue(TEXT("a macro library is refused"), Errors->GetException().Contains(TEXT("macro library")));
		Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	It(TEXT("leaves both Blueprints' status and dirty state alone"), [this]()
	{
		UBlueprint* Old = Make(TEXT("StateOld"));
		UBlueprint* New = Make(TEXT("StateNew"));
		Write(Old, HelloDsl);
		Write(New, GoodbyeDsl);
		const EBlueprintStatus OldStatus = Old->Status;
		const EBlueprintStatus NewStatus = New->Status;
		const bool bOldDirty = Old->GetOutermost()->IsDirty();
		const bool bNewDirty = New->GetOutermost()->IsDirty();

		Diff(Old, New);

		TestEqual(TEXT("old status"), Old->Status, OldStatus);
		TestEqual(TEXT("new status"), New->Status, NewStatus);
		TestEqual(TEXT("old dirty"), Old->GetOutermost()->IsDirty(), bOldDirty);
		TestEqual(TEXT("new dirty"), New->GetOutermost()->IsDirty(), bNewDirty);
	});

	It(TEXT("leaves no session on a scope the caller had not read"), [this]()
	{
		UBlueprint* Old = Make(TEXT("LeakOld"));
		UBlueprint* New = Make(TEXT("LeakNew"));
		Write(Old, HelloDsl);
		Write(New, GoodbyeDsl);
		const FString Scope = UEdGraphSchema_K2::GN_EventGraph.ToString();
		UE::GraphDsl::FGraphDslSessionManager& Sessions = UE::GraphDsl::FGraphDslService::Get().GetSessionManager();
		const FName DomainName = UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain::Get().GetInfo().DomainName;
		Sessions.Remove(Old->GetPathName(), Scope, DomainName);
		Sessions.Remove(New->GetPathName(), Scope, DomainName);

		Diff(Old, New);

		TestNull(TEXT("old side session"), Sessions.Find(Old->GetPathName(), Scope, DomainName));
		TestNull(TEXT("new side session"), Sessions.Find(New->GetPathName(), Scope, DomainName));
	});

	Describe(TEXT("node id styles"), [this]()
	{
		It(TEXT("tells a palette type id used as a Graph DSL call head where to find a reference"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("PaletteHead"));
			AddExpectedErrorPlain(TEXT("Apply failed"), EAutomationExpectedErrorFlags::Contains, -1);
			Write(Blueprint, TEXT("(event DoThing\n\t(`Development|PrintString` \"hello\"))\n"));
			const FString Message = Errors->GetException();
			TestTrue(FString::Printf(TEXT("names palette type ids (got: %s)"), *Message), Message.Contains(TEXT("palette type id")));
			TestTrue(TEXT("points to FindNodeReferences"), Message.Contains(TEXT("FindNodeReferences")));
			Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		});

		It(TEXT("keeps the palette hint off the dialect's own pipe heads"), [this]()
		{
			for (const TCHAR* Head : { TEXT("Timeline|DoesNotExist"), TEXT("|MakeArrya") })
			{
				UBlueprint* Blueprint = Make(TEXT("PipeHeads"));
				AddExpectedErrorPlain(TEXT("Apply failed"), EAutomationExpectedErrorFlags::Contains, -1);
				Write(Blueprint, FString::Printf(TEXT("(event DoThing\n\t(`%s` \"hello\"))\n"), Head));
				const FString Message = Errors->GetException();
				TestFalse(FString::Printf(TEXT("no palette hint for %s (got: %s)"), Head, *Message), Message.Contains(TEXT("palette type id")));
				TestTrue(FString::Printf(TEXT("the write still failed for %s"), Head), !Message.IsEmpty());
				Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
			}
		});

		It(TEXT("points an unknown head with no suggestion to FindNodeReferences"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("NoSuggestion"));
			AddExpectedErrorPlain(TEXT("Apply failed"), EAutomationExpectedErrorFlags::Contains, -1);
			Write(Blueprint, TEXT("(event DoThing\n\t(`ZzzNoSuchOwner.ZzzNoSuchMember` \"hello\"))\n"));
			const FString Message = Errors->GetException();
			TestTrue(FString::Printf(TEXT("names FindNodeReferences (got: %s)"), *Message), Message.Contains(TEXT("FindNodeReferences")));
			Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		});

		It(TEXT("tells a Graph DSL reference given to CreateNode where to find a type id"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("ReferenceType"));
			UEdGraph* Graph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
			AddExpectedErrorPlain(TEXT("Could not create a node"), EAutomationExpectedErrorFlags::Contains, -1);
			Errors->CaptureErrorsIn([Graph]()
			{
				UBlueprintToolset::CreateNode(Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue, nullptr);
			});
			const FString Message = Errors->GetException();
			TestTrue(FString::Printf(TEXT("names Graph DSL references (got: %s)"), *Message), Message.Contains(TEXT("Graph DSL reference")));
			TestTrue(TEXT("points to FindNodeTypes"), Message.Contains(TEXT("FindNodeTypes")));
			TestFalse(TEXT("names no Python verb"), Message.Contains(TEXT("find_node_types")));
			Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		});

		It(TEXT("finds a node's reference by its palette name"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("FindReferences"));
			const FString Result = FindReferences(Blueprint->GetPathName(), TEXT("print string"));
			TestTrue(FString::Printf(TEXT("the reference is listed (got: %s)"), *Result.Left(600)),
				Result.Contains(TEXT("`KismetSystemLibrary.PrintString` (palette: ")));
		});

		It(TEXT("says when nothing matches"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("FindNothing"));
			TestEqual(TEXT("no matches"), FindReferences(Blueprint->GetPathName(), TEXT("zzzqqqnotanode")),
				FString(TEXT("No node references match \"zzzqqqnotanode\".")));
		});

		It(TEXT("caps a broad query and says how many more"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("FindCap"));
			const FString Result = FindReferences(Blueprint->GetPathName(), TEXT("get"));
			TArray<FString> Lines;
			Result.ParseIntoArrayLines(Lines);
			if (TestTrue(TEXT("the query lists matches"), Lines.Num() > 1))
			{
				TestEqual(TEXT("fifty matches plus the cap line"), Lines.Num(), 51);
				TestTrue(FString::Printf(TEXT("cap line (got: %s)"), *Lines.Last()),
					Lines.Last().EndsWith(TEXT(" more matches; refine the query.")));
			}
		});

		It(TEXT("searches a function library's function graph"), [this]()
		{
			UE::GraphDsl::TestKit::TGraphDslAssetFixture<UBlueprint> Library(TEXT("/Temp/GraphDslDiff_FunctionLibrary"), TEXT("Library"),
				[this](UPackage* Package, const TCHAR* AssetName)
				{
					Package->ClearFlags(RF_Transient);
					UBlueprint* Created = FKismetEditorUtilities::CreateBlueprint(
						UBlueprintFunctionLibrary::StaticClass(), Package, FName(AssetName), BPTYPE_FunctionLibrary,
						UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
					Temp.Fixtures.Fixtures.Add(Created);
					return Created;
				});
			AddOwnFunction(*Library.Asset, TEXT("LibraryFunction"), TEXT("Test"));
			const FString Result = FindReferences(Library.Path, TEXT("print string"));
			TestTrue(FString::Printf(TEXT("the reference is listed (got: %s)"), *Result.Left(300)),
				Result.Contains(TEXT("KismetSystemLibrary.PrintString")));
		});

		It(TEXT("refuses FindNodeReferences on a Blueprint subclass"), [this]()
		{
			UE::GraphDsl::TestKit::TGraphDslAssetFixture<ULevelScriptBlueprint> LevelScript(TEXT("/Temp/GraphDslDiff_FindNodesSubclass"));
			AddExpectedErrorPlain(TEXT("assets are not supported"), EAutomationExpectedErrorFlags::Contains, -1);
			Errors->CaptureErrorsIn([&LevelScript]()
			{
				UBlueprintDslToolset::FindNodeReferences(LevelScript.Path, TEXT("print"));
			});
			TestTrue(TEXT("the subclass is refused"), Errors->GetException().Contains(TEXT("assets are not supported")));
			Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		});
	});

	Describe(TEXT("Read sessions"), [this]()
	{
		It(TEXT("survives a read of another scope"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("TwoScopes"));
			Write(Blueprint, HelloDsl);
			const FString Revision = Read(Blueprint).Revision;
			Read(Blueprint, UEdGraphSchema_K2::GN_EventGraph.ToString());
			const FString Edited = Edit(Blueprint, TEXT("\"hello\""), TEXT("\"changed\""), Revision, FString());
			TestTrue(TEXT("the first read's revision still edits"), Edited.Contains(TEXT("\"changed\"")));
		});

		It(TEXT("goes stale when the asset really changes after the read"), [this]()
		{
			UBlueprint* Blueprint = Make(TEXT("RealChange"));
			Write(Blueprint, HelloDsl);
			const FString Revision = Read(Blueprint).Revision;
			Blueprint->Modify();
			AddOwnFunction(*Blueprint, TEXT("DiffLate"), TEXT("Test"));

			AddExpectedErrorPlain(TEXT("Stale revision:"));
			Edit(Blueprint, TEXT("\"hello\""), TEXT("\"changed\""), Revision, FString());
			TestTrue(TEXT("the edit was refused"), Errors->GetException().Contains(TEXT("Stale revision:")));
			Errors = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		});
	});

	Describe(TEXT("with an Edit session open on a diffed Blueprint"), [this]()
	{
		auto ExpectEditAfterDiff = [this](const TCHAR* Name, const FString& Scope)
		{
			UBlueprint* Old = Make(*FString::Printf(TEXT("%sOld"), Name));
			UBlueprint* New = Make(*FString::Printf(TEXT("%sNew"), Name));
			Write(Old, HelloDsl);
			Write(New, GoodbyeDsl);
			const FString Revision = Read(Old, Scope).Revision;

			Diff(Old, New);
			Diff(New, Old);

			const FString Edited = Edit(Old, TEXT("\"hello\""), TEXT("\"changed\""), Revision, Scope);
			TestTrue(TEXT("the earlier revision still edits"), Edited.Contains(TEXT("\"changed\"")));
		};

		It(TEXT("keeps a whole-asset revision editable"), [this, ExpectEditAfterDiff]()
		{
			ExpectEditAfterDiff(TEXT("SessionAsset"), FString());
		});

		It(TEXT("keeps a graph-scoped revision editable"), [this, ExpectEditAfterDiff]()
		{
			ExpectEditAfterDiff(TEXT("SessionGraph"), UEdGraphSchema_K2::GN_EventGraph.ToString());
		});
	});
}

} // namespace BlueprintDslDiffTestScope

#endif // WITH_DEV_AUTOMATION_TESTS
