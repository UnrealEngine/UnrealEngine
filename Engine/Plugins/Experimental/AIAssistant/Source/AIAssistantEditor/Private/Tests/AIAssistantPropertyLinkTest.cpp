// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantPropertyLink.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

#include "AIAssistantHostServices.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FAIAssistantPropertyLinkTest, "AIAssistant.Assistant.PropertyLink", AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantPropertyLinkTest)

void FAIAssistantPropertyLinkTest::Define()
{
	using namespace UE::AIAssistant;

	Describe(TEXT("SplitPropertyLink"), [this]
	{
		It(TEXT("returns the property and the asset path without the query"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/Enemies/B_Golem.B_Golem?property=Health"), AssetPath), TEXT("Health"));
			TestEqual(TEXT("AssetPath"), AssetPath, TEXT("/Game/Enemies/B_Golem.B_Golem"));
		});

		It(TEXT("decodes a percent-encoded property name"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/B.B?property=Max%20Health"), AssetPath), TEXT("Max Health"));
		});

		It(TEXT("finds the property among other parameters"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/B.B?view=details&property=Health"), AssetPath), TEXT("Health"));
		});

		It(TEXT("keeps a question mark in a graph name when no property follows"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/B.B:What?Now"), AssetPath), FString());
			TestEqual(TEXT("AssetPath"), AssetPath, TEXT("/Game/B.B:What?Now"));
		});

		It(TEXT("keeps a question mark in the property name"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/B.B?property=Is%20Dead?"), AssetPath), TEXT("Is Dead?"));
			TestEqual(TEXT("AssetPath"), AssetPath, TEXT("/Game/B.B"));
		});

		It(TEXT("splits after a question mark in a graph name"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/B.B:What?Now?property=Health"), AssetPath), TEXT("Health"));
			TestEqual(TEXT("AssetPath"), AssetPath, TEXT("/Game/B.B:What?Now"));
		});

		It(TEXT("returns no property for a link that ends in a question mark"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/B.B:Is%20Dead?"), AssetPath), FString());
			TestEqual(TEXT("AssetPath"), AssetPath, TEXT("/Game/B.B:Is%20Dead?"));
		});

		It(TEXT("returns no property for a link without a query"), [this]
		{
			FString AssetPath;
			TestEqual(TEXT("Property"), SplitPropertyLink(TEXT("/Game/B.B:EventGraph"), AssetPath), FString());
			TestEqual(TEXT("AssetPath"), AssetPath, TEXT("/Game/B.B:EventGraph"));
		});
	});

	Describe(TEXT("FindPropertyForLink"), [this]
	{
		It(TEXT("finds a property by its name"), [this]
		{
			const FProperty* Property = FindPropertyForLink(AActor::StaticClass(), TEXT("InitialLifeSpan"));
			TestEqual(TEXT("Property"), Property ? Property->GetFName() : NAME_None, FName(TEXT("InitialLifeSpan")));
		});

		It(TEXT("finds a property by the name the details panel shows"), [this]
		{
			const FProperty* Property = FindPropertyForLink(AActor::StaticClass(), TEXT("initial life span"));
			TestEqual(TEXT("Property"), Property ? Property->GetFName() : NAME_None, FName(TEXT("InitialLifeSpan")));
		});

		It(TEXT("finds nothing for a name the class does not have"), [this]
		{
			TestNull(TEXT("Property"), FindPropertyForLink(AActor::StaticClass(), TEXT("NoSuchProperty")));
		});
	});

	Describe(TEXT("GetAssetInfo"), [this]
	{
		It(TEXT("reports a property link's asset under the link the page sent"), [this]
		{
			const FString Link = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial?property=Health");
			const TOptional<FAssistantAssetInfo> Info = CreateEditorWebApplicationHostServices().GetAssetInfo(Link);
			if (!TestTrue(TEXT("Found"), Info.IsSet()))
			{
				return;
			}
			TestEqual(TEXT("FullPath"), Info->FullPath, Link);
			TestEqual(TEXT("AssetType"), Info->AssetType, TEXT("Material"));
		});
	});

	Describe(TEXT("ShowBlueprintProperty"), [this]
	{
		It(TEXT("opens nothing for an asset that does not exist"), [this]
		{
			TestFalse(TEXT("Shown"), ShowBlueprintProperty(FSoftObjectPath(TEXT("/Game/AIAssistantTests/Missing.Missing")), TEXT("Health")));
		});

		It(TEXT("opens nothing for an asset that is not a Blueprint"), [this]
		{
			TestFalse(TEXT("Shown"), ShowBlueprintProperty(FSoftObjectPath(TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")), TEXT("Health")));
		});

		It(TEXT("opens a Blueprint on its Class Defaults"), [this]
		{
			if (!TestNotNull(TEXT("Editor"), GEditor))
			{
				return;
			}
			UPackage* const Package = CreatePackage(TEXT("/Temp/AIAssistantPropertyLinkSpec"));
			UBlueprint* const Blueprint = FKismetEditorUtilities::CreateBlueprint(
				AActor::StaticClass(), Package, TEXT("PropertyLinkSpecBlueprint"),
				BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
			if (!TestNotNull(TEXT("Blueprint"), Blueprint))
			{
				return;
			}
			TestTrue(TEXT("Shown"), ShowBlueprintProperty(FSoftObjectPath(Blueprint), TEXT("InitialLifeSpan")));
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(Blueprint);
			Blueprint->ClearFlags(RF_Public | RF_Standalone);
			Blueprint->MarkAsGarbage();
			Package->MarkAsGarbage();
		});
	});

	Describe(TEXT("RevealAsset"), [this]
	{
		It(TEXT("reveals a property link's asset path without the query"), [this]
		{
			AddExpectedMessagePlain(TEXT("Asset not found at path: /Game/AIAssistantTests/Missing.Missing"), ELogVerbosity::Warning);
			CreateEditorWebApplicationHostServices().RevealAsset(TEXT("/Game/AIAssistantTests/Missing.Missing?property=Health"));
		});
	});
}

#endif
