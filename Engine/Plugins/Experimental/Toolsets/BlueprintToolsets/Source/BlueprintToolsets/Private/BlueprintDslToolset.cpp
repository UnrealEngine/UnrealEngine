// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslToolset.h"

#include "BlueprintDslDomain.h"
#include "BlueprintDslDomainInternal.h"
#include "BlueprintDslOps.h"
#include "BlueprintDslSupport.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BlueprintEditorLibrary/BlueprintReferences.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GraphDsl/DslNames.h"
#include "GraphDsl/DslTextEdits.h"
#include "GraphDsl/GraphDslDocs.h"
#include "GraphDsl/GraphDslErrorCodes.h"
#include "GraphDsl/GraphDslService.h"
#include "Kismet/KismetStringLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "ToolsetRegistry/AssetHelpers.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"

namespace
{
	// Converts the reflected tool input to the core edit type.
	TArray<UE::GraphDsl::FDslTextEdit> ToCoreEdits(const TArray<FGraphDslTextReplacement>& BoundaryEdits)
	{
		TArray<UE::GraphDsl::FDslTextEdit> Out;
		Out.Reserve(BoundaryEdits.Num());
		for (const FGraphDslTextReplacement& E : BoundaryEdits)
		{
			UE::GraphDsl::FDslTextEdit CoreEdit;
			CoreEdit.OldString  = E.OldString;
			CoreEdit.NewString  = E.NewString;
			CoreEdit.bReplaceAll = E.bReplaceAll;
			Out.Add(MoveTemp(CoreEdit));
		}
		return Out;
	}

	// Omits a canonical payload the caller can already reproduce byte-for-byte.
	FGraphDslWriteResult ToWriteResult(UE::GraphDsl::FGraphDslResult&& CoreResult)
	{
		FGraphDslWriteResult Out;
		Out.bDslOmitted = CoreResult.bDslMatchesInput;
		if (!Out.bDslOmitted)
		{
			Out.Dsl = MoveTemp(CoreResult.Dsl);
		}
		Out.Revision = MoveTemp(CoreResult.Revision);
		Out.Warnings = MoveTemp(CoreResult.Warnings);
		return Out;
	}

	UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain& BlueprintDomain()
	{
		return UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain::Get();
	}

	/** Whether loading ObjectPath would load a whole package the user hasn't opened: the path names a
	 *  sub-object or a map, and its package is not in memory. Checked without loading anything. */
	bool WouldLoadUnopenedPackage(const FSoftObjectPath& ObjectPath)
	{
		if (ObjectPath.IsNull() || FindPackage(nullptr, *ObjectPath.GetLongPackageName()) != nullptr)
		{
			return false;
		}
		if (!ObjectPath.GetSubPathString().IsEmpty())
		{
			return true;
		}
		// A package-only path loads the package's same-named asset, so look that asset up instead.
		const FSoftObjectPath LookupPath = ObjectPath.GetAssetFName().IsNone()
			? FSoftObjectPath(FTopLevelAssetPath(ObjectPath.GetLongPackageFName(), FName(FPackageName::GetShortName(ObjectPath.GetLongPackageName()))))
			: ObjectPath;
		const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(LookupPath);
		return AssetData.IsValid() && AssetData.AssetClassPath == UWorld::StaticClass()->GetClassPathName();
	}

	// Loads the Blueprint at AssetPath for Diff and FindNodeReferences, raising a script error on failure.
	UBlueprint* LoadBlueprintForDiff(const FString& AssetPath)
	{
		const FSoftObjectPath ObjectPath(AssetPath);
		if (WouldLoadUnopenedPackage(ObjectPath))
		{
			UKismetSystemLibrary::RaiseScriptError(UE::GraphDsl::FGraphDslError::Make(
				UE::GraphDsl::ErrorCodes::AssetPackageNotLoaded, UE::GraphDsl::EGraphDslErrorKind::BadArgs,
				FString::Printf(TEXT("'%s' is inside %s, which isn't loaded; open it in the editor first."), *AssetPath, *ObjectPath.GetLongPackageName()))
				.FormatForModel());
			return nullptr;
		}
		return Cast<UBlueprint>(UE::ToolsetRegistry::LoadAssetForDiff(AssetPath, UBlueprint::StaticClass()));
	}
}  // namespace

FGraphDslReadResult UBlueprintDslToolset::Read(const FString& AssetPath, const FString& Scope, bool bIncludePositions)
{
	using namespace UE::GraphDsl;

	TValueOrError<FGraphDslResult, FGraphDslError> Result =
		FGraphDslService::Get().Read(BlueprintDomain(), AssetPath, Scope, bIncludePositions);

	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FGraphDslReadResult();
	}

	FGraphDslResult CoreResult = Result.StealValue();
	FGraphDslReadResult Out;
	Out.Dsl      = MoveTemp(CoreResult.Dsl);
	Out.Revision = MoveTemp(CoreResult.Revision);
	return Out;
}

FGraphDslWriteResult UBlueprintDslToolset::Write(const FString& AssetPath, const FString& Dsl, const FString& Scope)
{
	using namespace UE::GraphDsl;

	TValueOrError<FGraphDslResult, FGraphDslError> Result =
		FGraphDslService::Get().Write(BlueprintDomain(), AssetPath, Dsl, Scope);

	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FGraphDslWriteResult();
	}

	return ToWriteResult(Result.StealValue());
}

FGraphDslWriteResult UBlueprintDslToolset::Edit(
	const FString& AssetPath,
	const TArray<FGraphDslTextReplacement>& Edits,
	const FString& Revision,
	const FString& Scope)
{
	TArray<UE::GraphDsl::FDslTextEdit> CoreEdits = ToCoreEdits(Edits);

	TValueOrError<UE::GraphDsl::FGraphDslResult, UE::GraphDsl::FGraphDslError> Result =
		UE::GraphDsl::FGraphDslService::Get().Edit(BlueprintDomain(), AssetPath, CoreEdits, Revision, Scope);

	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FGraphDslWriteResult();
	}

	return ToWriteResult(Result.StealValue());
}

FString UBlueprintDslToolset::Docs()
{
	using namespace UE::GraphDsl;

	return GetCommonGrammarDocs() + TEXT("\n") + DialectDocsFor(BlueprintDomain());
}

FString UBlueprintDslToolset::Schema(const FString& AssetPath, const FString& NodeType)
{
	using namespace UE::GraphDsl;

	TValueOrError<FString, FGraphDslError> Result =
		FGraphDslService::Get().NodeSchema(BlueprintDomain(), AssetPath, NodeType);
	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FString();
	}
	return Result.StealValue();
}

namespace
{
	/**
	 * Reads one graph's DSL without leaving the asset's sessions changed: the session the read would
	 * replace is put back, or removed when the caller held none.
	 */
	bool ReadGraphText(UBlueprint* Blueprint, const FString& GraphName, FString& OutText)
	{
		using namespace UE::GraphDsl;

		FGraphDslService& Service = FGraphDslService::Get();
		FGraphDslSessionManager& Sessions = Service.GetSessionManager();
		const FString Scope = Names::CanonicalScope(Names::EncodeScopeSegment(GraphName));
		const FString SessionPath = Blueprint->GetPathName();
		const FName DomainName = BlueprintDomain().GetInfo().DomainName;
		const FGraphDslSession* Existing = Sessions.Find(SessionPath, Scope, DomainName);
		const TOptional<FGraphDslSession> Saved = Existing ? TOptional<FGraphDslSession>(*Existing) : TOptional<FGraphDslSession>();

		TValueOrError<FGraphDslResult, FGraphDslError> Result =
			Service.Read(BlueprintDomain(), SessionPath, Scope, /*bIncludePositions*/ false);
		if (Saved.IsSet())
		{
			Sessions.Record(*Saved);
		}
		else
		{
			Sessions.Remove(SessionPath, Scope, DomainName);
		}
		if (Result.HasError())
		{
			UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
			return false;
		}
		OutText = MoveTemp(Result.GetValue().Dsl);
		return true;
	}

	// Class defaults as the actor state when the CDO is an actor, otherwise the CDO's class and properties.
	TSharedPtr<FJsonValue> CanonicalDefaults(UBlueprint* Blueprint)
	{
		UObject* Defaults = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
		if (AActor* DefaultActor = Cast<AActor>(Defaults))
		{
			return MakeShared<FJsonValueObject>(UE::ToolsetRegistry::CanonicalActorStateJson(DefaultActor));
		}

		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		if (Defaults)
		{
			Result->SetStringField(TEXT("class"), Defaults->GetClass()->GetPathName());
			Result->SetObjectField(TEXT("properties"), UE::ToolsetRegistry::CanonicalProperties(Defaults));
		}
		return MakeShared<FJsonValueObject>(Result);
	}

	TArray<FString> GraphNames(UBlueprint* Blueprint)
	{
		TArray<FString> Names;
		for (const UE::GraphDsl::BlueprintDsl::FBlueprintDslGraphInfo& Info : UE::GraphDsl::BlueprintDsl::NativeOps().GetGraphInfos(Blueprint))
		{
			Names.Add(Info.Name);
		}
		return Names;
	}
}  // namespace

FString UBlueprintDslToolset::Diff(const FString& OldAssetPath, const FString& NewAssetPath)
{
	UBlueprint* OldBlueprint = LoadBlueprintForDiff(OldAssetPath);
	if (!OldBlueprint)
	{
		return FString();
	}
	UBlueprint* NewBlueprint = LoadBlueprintForDiff(NewAssetPath);
	if (!NewBlueprint)
	{
		return FString();
	}
	for (UBlueprint* Blueprint : { OldBlueprint, NewBlueprint })
	{
		UE::GraphDsl::FGraphDslError Error;
		if (!UE::GraphDsl::BlueprintDsl::RequireBlueprint(Blueprint, Error))
		{
			UKismetSystemLibrary::RaiseScriptError(Error.FormatForModel());
			return FString();
		}
	}

	const TArray<FString> OldGraphs = GraphNames(OldBlueprint);
	const TArray<FString> NewGraphs = GraphNames(NewBlueprint);
	TArray<FString> AllGraphs = OldGraphs;
	for (const FString& Name : NewGraphs)
	{
		AllGraphs.AddUnique(Name);
	}

	FString Sections;
	for (const FString& Name : AllGraphs)
	{
		FString OldText;
		FString NewText;
		if ((OldGraphs.Contains(Name) && !ReadGraphText(OldBlueprint, Name, OldText))
			|| (NewGraphs.Contains(Name) && !ReadGraphText(NewBlueprint, Name, NewText)))
		{
			return FString();
		}
		if (OldText != NewText)
		{
			Sections += FString::Printf(TEXT("graph %s\n%s"), *Name, *UKismetStringLibrary::DiffString(OldText, NewText));
		}
	}

	return UE::ToolsetRegistry::DiffCanonicalJson(CanonicalDefaults(OldBlueprint), CanonicalDefaults(NewBlueprint)) + Sections;
}

FString UBlueprintDslToolset::FindNodeReferences(const FString& AssetPath, const FString& Query)
{
	constexpr int32 MaxMatches = 50;

	UBlueprint* Blueprint = LoadBlueprintForDiff(AssetPath);
	if (!Blueprint)
	{
		return FString();
	}
	UE::GraphDsl::FGraphDslError Error;
	if (!UE::GraphDsl::BlueprintDsl::RequireBlueprint(Blueprint, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(Error.FormatForModel());
		return FString();
	}
	const TArray<UE::GraphDsl::BlueprintDsl::FBlueprintDslGraphInfo> Infos = UE::GraphDsl::BlueprintDsl::NativeOps().GetGraphInfos(Blueprint);
	const UE::GraphDsl::BlueprintDsl::FBlueprintDslGraphInfo* Searched = Infos.FindByPredicate(
		[](const UE::GraphDsl::BlueprintDsl::FBlueprintDslGraphInfo& Info) { return Info.bMainEventGraph; });
	if (!Searched)
	{
		Searched = Infos.FindByPredicate(
			[](const UE::GraphDsl::BlueprintDsl::FBlueprintDslGraphInfo& Info) { return Info.bFunctionGraph; });
	}
	UEdGraph* Graph = Searched ? Searched->Graph : nullptr;
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("This Blueprint has no event or function graph to search."));
		return FString();
	}

	const TArray<FBlueprintNodeReferenceMatch> Matches = UE::BlueprintReferences::FindNodeReferences(*Graph, Query);
	if (Matches.IsEmpty())
	{
		return FString::Printf(TEXT("No node references match \"%s\"."), *Query);
	}
	FString Result;
	for (int32 Index = 0; Index < Matches.Num() && Index < MaxMatches; ++Index)
	{
		const FBlueprintNodeReferenceMatch& Match = Matches[Index];
		Result += FString::Printf(TEXT("`%s` (palette: %s > %s)\n"), *Match.Reference, *Match.Category.ToString(), *Match.PaletteName.ToString());
	}
	if (Matches.Num() > MaxMatches)
	{
		Result += FString::Printf(TEXT("%d more matches; refine the query.\n"), Matches.Num() - MaxMatches);
	}
	return Result;
}

bool UBlueprintDslToolset::ServesBlueprintClass(const UBlueprint* Blueprint)
{
	return Blueprint && UE::BlueprintDsl::IsServedBlueprintClass(Blueprint->GetClass());
}

bool UBlueprintDslToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
