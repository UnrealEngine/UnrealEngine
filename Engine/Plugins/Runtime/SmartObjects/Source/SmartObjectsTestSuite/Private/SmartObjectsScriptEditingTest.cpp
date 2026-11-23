// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/DataValidation.h"
#include "SmartObjectDefinition.h"
#include "SmartObjectPersistentCollection.h"
#include "SmartObjectsEditorSubsystem.h"
#include "SmartObjectTestTypes.h"
#include "SmartObjectTypes.h"
#include "UObject/Package.h"
#include "UObject/PropertyAccessUtil.h"
#include "WorldConditions/SmartObjectWorldConditionObjectTagQuery.h"
#include "WorldConditions/SmartObjectWorldConditionSchema.h"

namespace UE::SmartObject::Tests::ScriptEditing
{
	FString CaptureScriptErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	/** Sets a property on the definition the way Python's set_editor_property does, including the change notifications. */
	template<typename T>
	bool SetAsScript(USmartObjectDefinition& Definition, const FName PropertyName, const T& Value)
	{
		const FProperty* Property = USmartObjectDefinition::StaticClass()->FindPropertyByName(PropertyName);
		return Property != nullptr && PropertyAccessUtil::SetPropertyValue_Object(Property, &Definition, Property, &Value, 0,
			PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Always) == EPropertyAccessResultFlags::Success;
	}

	/** A definition asset in a temporary package: Slots and Preconditions are EditDefaultsOnly, which a script can set only on an asset. */
	struct FScopedDefinitionAsset
	{
		FScopedDefinitionAsset()
		{
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/SmartObjectsScriptEditing_%s"), *FGuid::NewGuid().ToString()));
			Definition = NewObject<USmartObjectDefinition>(Package, TEXT("Definition"), RF_Public | RF_Standalone);
		}
		~FScopedDefinitionAsset()
		{
			Definition->ClearFlags(RF_Public | RF_Standalone);
			Definition->MarkAsGarbage();
		}
		USmartObjectDefinition* Definition = nullptr;
	};

	FWorldConditionQueryDefinition MakeQuery(const FWorldConditionEditable& Row)
	{
		FWorldConditionQueryDefinition Query;
		Query.SetSchemaClass(USmartObjectWorldConditionSchema::StaticClass());
		Query.AddCondition(Row);
		return Query;
	}
}

// Slots replaced from script get the repairs the editor's Add Slot applies: unique IDs and a precondition schema.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSmartObjectsScriptEditingSlotRepairTest, "System.AI.SmartObjects.ScriptEditing.SlotRepair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSmartObjectsScriptEditingSlotRepairTest::RunTest(const FString& Parameters)
{
	using namespace UE::SmartObject::Tests::ScriptEditing;

	const FScopedDefinitionAsset Asset;
	USmartObjectDefinition* Definition = Asset.Definition;
	FSmartObjectSlotDefinition First;
	First.ID = FGuid::NewGuid();
	FSmartObjectSlotDefinition Duplicate = First;
	FSmartObjectSlotDefinition Fresh; // A script-constructed slot has a zero ID and no precondition schema.
	const TArray<FSmartObjectSlotDefinition> NewSlots = { First, Duplicate, Fresh };
	AddExpectedMessagePlain(TEXT("slot 1 had the ID of an earlier slot and was given a new one"), ELogVerbosity::Warning);
	if (!TestTrue(TEXT("The slots are set as a script sets them"), SetAsScript(*Definition, TEXT("Slots"), NewSlots)))
	{
		return false;
	}

	const TConstArrayView<FSmartObjectSlotDefinition> Slots = Definition->GetSlots();
	TestEqual(TEXT("The first slot keeps its ID"), Slots[0].ID, First.ID);
	TestTrue(TEXT("The duplicated ID is replaced"), Slots[1].ID.IsValid() && Slots[1].ID != First.ID);
	TestTrue(TEXT("The zero ID is replaced"), Slots[2].ID.IsValid() && Slots[2].ID != Slots[1].ID && Slots[2].ID != First.ID);
	for (const FSmartObjectSlotDefinition& Slot : Slots)
	{
		TestTrue(TEXT("Every slot query has a schema"), Slot.SelectionPreconditions.GetSchemaClass().Get() != nullptr);
	}
	TestTrue(TEXT("The definition's own query has a schema"), Definition->GetPreconditions().GetSchemaClass().Get() != nullptr);

	const FProperty* SlotIDProperty = FSmartObjectSlotReference::StaticStruct()->FindPropertyByName(TEXT("SlotID"));
	const FProperty* IndexProperty = FSmartObjectSlotReference::StaticStruct()->FindPropertyByName(TEXT("Index"));
	if (TestNotNull(TEXT("SlotID is reflected"), SlotIDProperty) && TestNotNull(TEXT("Index is reflected"), IndexProperty))
	{
		TestTrue(TEXT("A slot link's target is editable"), SlotIDProperty->HasAnyPropertyFlags(CPF_Edit) && !SlotIDProperty->HasAnyPropertyFlags(CPF_EditConst));
		TestTrue(TEXT("Its index is readable but resolved by the definition"), IndexProperty->HasAllPropertyFlags(CPF_Edit | CPF_EditConst));
	}
	return true;
}

// A query edited from script is recompiled, as the details panel does, so it takes effect without a save and reload.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSmartObjectsScriptEditingPreconditionsTest, "System.AI.SmartObjects.ScriptEditing.PreconditionsRecompile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSmartObjectsScriptEditingPreconditionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SmartObject::Tests::ScriptEditing;

	const FWorldConditionQueryDefinition Query = MakeQuery(
		FWorldConditionEditable(0, EWorldConditionOperator::Copy, FConstStructView::Make(FSmartObjectWorldConditionObjectTagQuery())));

	const FScopedDefinitionAsset Asset;
	USmartObjectDefinition* Definition = Asset.Definition;
	if (!TestTrue(TEXT("The preconditions are set as a script sets them"), SetAsScript(*Definition, TEXT("Preconditions"), Query)))
	{
		return false;
	}
	TestTrue(TEXT("The edited preconditions are compiled"), Definition->GetPreconditions().IsValid());

	TArray<FSmartObjectSlotDefinition> Slots;
	Slots.AddDefaulted();
	Slots[0].SelectionPreconditions = Query;
	if (!TestTrue(TEXT("The slots are set as a script sets them"), SetAsScript(*Definition, TEXT("Slots"), Slots)))
	{
		return false;
	}
	TestTrue(TEXT("An edited slot query is compiled"), Definition->GetSlots()[0].SelectionPreconditions.IsValid());
	return true;
}

// The runtime builds a query's context data from the definition's schema, so a script cannot give a query a schema outside that hierarchy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSmartObjectsScriptEditingSchemaTest, "System.AI.SmartObjects.ScriptEditing.QuerySchema",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSmartObjectsScriptEditingSchemaTest::RunTest(const FString& Parameters)
{
	using namespace UE::SmartObject::Tests::ScriptEditing;

	const FScopedDefinitionAsset Asset;
	USmartObjectDefinition* Definition = Asset.Definition;

	FWorldConditionQueryDefinition Unrelated;
	Unrelated.SetSchemaClass(USmartObjectTestUnrelatedSchema::StaticClass());
	if (!TestTrue(TEXT("The preconditions are set as a script sets them"), SetAsScript(*Definition, TEXT("Preconditions"), Unrelated)))
	{
		return false;
	}
	TestTrue(TEXT("A schema outside the definition's hierarchy is replaced by the definition's"),
		Definition->GetPreconditions().GetSchemaClass().Get() == Definition->GetWorldConditionSchemaClass().Get());

	FWorldConditionQueryDefinition Base;
	Base.SetSchemaClass(UWorldConditionSchema::StaticClass());
	SetAsScript(*Definition, TEXT("Preconditions"), Base);
	TestTrue(TEXT("A base of the definition's schema is kept"), Definition->GetPreconditions().GetSchemaClass().Get() == UWorldConditionSchema::StaticClass());

	TArray<FSmartObjectSlotDefinition> Slots;
	Slots.AddDefaulted();
	Slots[0].SelectionPreconditions = Unrelated;
	if (!TestTrue(TEXT("The slots are set as a script sets them"), SetAsScript(*Definition, TEXT("Slots"), Slots)))
	{
		return false;
	}
	TestTrue(TEXT("A slot query's unrelated schema is replaced too"),
		Definition->GetSlots()[0].SelectionPreconditions.GetSchemaClass().Get() == Definition->GetWorldConditionSchemaClass().Get());
	return true;
}

// Conditions the editor's pickers refuse are reported by data validation (as warnings) when a script produces them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSmartObjectsScriptEditingDataValidationTest, "System.AI.SmartObjects.ScriptEditing.DataValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSmartObjectsScriptEditingDataValidationTest::RunTest(const FString& Parameters)
{
	using namespace UE::SmartObject::Tests::ScriptEditing;

	const FScopedDefinitionAsset Asset;
	USmartObjectDefinition* Definition = Asset.Definition;
	SetAsScript(*Definition, TEXT("Preconditions"), MakeQuery(FWorldConditionEditable()));

	FDataValidationContext Context;
	static_cast<const UObject*>(Definition)->IsDataValid(Context); // Protected on the definition, public on UObject (as the validator calls it).
	const bool bReported = Context.GetIssues().ContainsByPredicate([](const FDataValidationContext::FIssue& Issue)
		{
			const FString Text = Issue.TokenizedMessage.IsValid() ? Issue.TokenizedMessage->ToText().ToString() : Issue.Message.ToString();
			return Issue.Severity == EMessageSeverity::Warning && Text.Contains(TEXT("Preconditions: Condition 0 is empty."));
		});
	TestTrue(TEXT("An empty precondition row is reported as a warning"), bReported);
	return true;
}

// Script entry points: the World Partition collection build refuses what the Build menu cannot do, and the collection buttons are callable.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSmartObjectsScriptEditingEntryPointsTest, "System.AI.SmartObjects.ScriptEditing.EntryPoints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSmartObjectsScriptEditingEntryPointsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SmartObject::Tests::ScriptEditing;

	for (const TCHAR* Name : { TEXT("RebuildCollection"), TEXT("ClearCollection") })
	{
		const UFunction* Function = ASmartObjectPersistentCollection::StaticClass()->FindFunctionByName(Name);
		if (TestNotNull(Name, Function))
		{
			TestTrue(FString::Printf(TEXT("%s is exposed to Python"), Name), Function->HasMetaData(TEXT("PythonCallable")));
		}
	}

	const UFunction* Build = USmartObjectsEditorSubsystem::StaticClass()->FindFunctionByName(TEXT("BuildWorldPartitionCollections"));
	if (TestNotNull(TEXT("BuildWorldPartitionCollections"), Build))
	{
		TestTrue(TEXT("The build is exposed to Python"), Build->HasMetaData(TEXT("PythonCallable")));
		TestFalse(TEXT("The build is not exposed to Blueprint"), Build->HasAnyFunctionFlags(FUNC_BlueprintCallable));
	}

	if (!TestNotNull(TEXT("The editor exists"), GEditor))
	{
		return false;
	}
	USmartObjectsEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<USmartObjectsEditorSubsystem>();
	if (!TestNotNull(TEXT("The Smart Objects editor subsystem exists"), Subsystem))
	{
		return false;
	}

	if (GEditor->PlayWorld != nullptr)
	{
		AddWarning(TEXT("A play session is running; the World Partition build refusals are not checked."));
		return true;
	}

	TestEqual(TEXT("Building None raises"), CaptureScriptErrors([Subsystem]() { Subsystem->BuildWorldPartitionCollections(nullptr); }),
		FString(TEXT("Pass the World Partition world to build; got None.")));

	UWorld* EditorWorld = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/false, TEXT("SmartObjectsScriptEditingWorld"));
	TestEqual(TEXT("Building a world without World Partition raises"), CaptureScriptErrors([Subsystem, EditorWorld]() { Subsystem->BuildWorldPartitionCollections(EditorWorld); }),
		FString::Printf(TEXT("World '%s' is not a World Partition world; rebuild its collection with ASmartObjectPersistentCollection.RebuildCollection."), *EditorWorld->GetName()));
	EditorWorld->DestroyWorld(/*bInformEngineOfWorld*/false);

	UWorld* GameWorld = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/false, TEXT("SmartObjectsScriptEditingGameWorld"));
	TestEqual(TEXT("Building a play-session world raises"), CaptureScriptErrors([Subsystem, GameWorld]() { Subsystem->BuildWorldPartitionCollections(GameWorld); }),
		FString(TEXT("Smart Object collections are built for the editor world, not for a play session.")));
	GameWorld->DestroyWorld(/*bInformEngineOfWorld*/false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
