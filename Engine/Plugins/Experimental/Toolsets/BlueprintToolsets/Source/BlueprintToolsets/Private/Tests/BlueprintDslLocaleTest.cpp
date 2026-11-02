// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintDslOps.h"
#include "BlueprintDslShared.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

namespace BlueprintDslLocaleTest
{
	constexpr EAutomationTestFlags SpecFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority;
}

// Unity builds concatenate files; scoping keeps these using-directives out of later files.
namespace BlueprintDslLocaleTestScope
{

using namespace UE::GraphDsl::BlueprintDsl;

// Locale-independent type IDs, tested with injected translations.
BEGIN_DEFINE_SPEC(FBlueprintDslLocaleSpec, "GraphDsl.Blueprint.Locale", BlueprintDslLocaleTest::SpecFlags)
	// Injects a translation for one localization entry; call again with the source to restore.
	static void SetTranslation(const TCHAR* Namespace, const TCHAR* Key, const FString& Source, const FString& Translation)
	{
		FTextLocalizationResource Resource;
		Resource.AddEntry(Namespace, Key, Source, Translation, /*InPriority=*/0);
		FTextLocalizationManager::Get().UpdateFromLocalizationResource(Resource);
	}

	// Tests that inspect live nodes use this temporary Blueprint and clear RF_Standalone afterward.
	UBlueprint* MakeScratch()
	{
		const FName Name = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("GraphDslLocaleBP"));
		UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
			AActor::StaticClass(), GetTransientPackage(), Name, BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (Blueprint)
		{
			Blueprint->SetFlags(RF_Transient);
		}
		return Blueprint;
	}
END_DEFINE_SPEC(FBlueprintDslLocaleSpec)

void FBlueprintDslLocaleSpec::Define()
{
	It(TEXT("keeps pin type ids English while the exec category is localized"), [this]()
	{
		// PinTypeDisplay drives exec classification, so a localized "Exec" must not leak.
		FBlueprintDslOps Ops;
		UBlueprint* Blueprint = MakeScratch();
		if (!TestNotNull(TEXT("scratch Blueprint"), Blueprint))
		{
			return;
		}
		ON_SCOPE_EXIT { Blueprint->ClearFlags(RF_Standalone); };
		const TArray<FBlueprintDslGraphInfo> Infos = Ops.GetGraphInfos(Blueprint);
		if (!TestTrue(TEXT("target graphs"), Infos.Num() > 0))
		{
			return;
		}
		const FBlueprintDslNodeResult Node = Ops.CreateNode(
			Infos[0].Graph, TEXT("KismetSystemLibrary.PrintString"), FIntPoint::ZeroValue);
		if (!TestTrue(FString::Printf(TEXT("node created (%s)"), *Node.Error), Node.bSuccess))
		{
			return;
		}
		const FString Source = TEXT("Exec");
		SetTranslation(TEXT("KismetSchema"), TEXT("Exec"), Source, TEXT("LOCTEST Exec"));
		ON_SCOPE_EXIT { SetTranslation(TEXT("KismetSchema"), TEXT("Exec"), Source, Source); };
		const FText Fresh = FText::AsLocalizable_Advanced(TEXT("KismetSchema"), TEXT("Exec"), *Source);
		TestTrue(TEXT("the injected translation resolves"),
			Fresh.ToString().Contains(TEXT("LOCTEST"), ESearchCase::CaseSensitive));
		bool bHasExec = false;
		for (const FBlueprintDslPinInfo& Pin : Ops.GetNodeInfo(Node.Node).InputPins)
		{
			bHasExec |= Pin.TypeId.Equals(TEXT("Exec"), ESearchCase::CaseSensitive);
		}
		TestTrue(TEXT("the exec pin type id stays English"), bHasExec);
	});

	It(TEXT("keeps variable type ids English while the Default category is localized"), [this]()
	{
		// The default variable category ships translated; the type id must read its source.
		FBlueprintDslOps Ops;
		UBlueprint* Blueprint = MakeScratch();
		if (!TestNotNull(TEXT("scratch Blueprint"), Blueprint))
		{
			return;
		}
		ON_SCOPE_EXIT { Blueprint->ClearFlags(RF_Standalone); };
		const TArray<FBlueprintDslGraphInfo> Infos = Ops.GetGraphInfos(Blueprint);
		if (!TestTrue(TEXT("target graphs"), Infos.Num() > 0))
		{
			return;
		}
		FEdGraphPinType BoolType;
		BoolType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
		if (!TestTrue(TEXT("member variable added"),
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("LocaleVar"), BoolType)))
		{
			return;
		}
		const FBlueprintDslNodeResult Node = Ops.CreateNode(
			Infos[0].Graph, TEXT("self.LocaleVar"), FIntPoint::ZeroValue);
		if (!TestTrue(FString::Printf(TEXT("getter created (%s)"), *Node.Error), Node.bSuccess))
		{
			return;
		}
		const FString Source = TEXT("Default");
		SetTranslation(TEXT("KismetSchema"), TEXT("Default"), Source, TEXT("LOCTEST Default"));
		ON_SCOPE_EXIT { SetTranslation(TEXT("KismetSchema"), TEXT("Default"), Source, Source); };
		const FText Fresh = FText::AsLocalizable_Advanced(TEXT("KismetSchema"), TEXT("Default"), *Source);
		TestTrue(TEXT("the injected translation resolves"),
			Fresh.ToString().Contains(TEXT("LOCTEST"), ESearchCase::CaseSensitive));
		TestEqual(TEXT("the getter's type id keeps the English category"),
			Ops.GetNodeInfo(Node.Node).TypeId, FString(TEXT("self.LocaleVar")));
	});

}
} // namespace BlueprintDslLocaleTestScope

#endif // WITH_DEV_AUTOMATION_TESTS
