// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/GameplayAbilitiesEditorTestTypes.h"

#include "AbilitySystemTestAttributeSet.h"
#include "GameplayEffectAttributeCaptureDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbilitiesEditorTestTypes)

UGameplayAbilitiesEditorTestExecution::UGameplayAbilitiesEditorTestExecution()
{
	const FGameplayAttribute Mana(FindFProperty<FProperty>(UAbilitySystemTestAttributeSet::StaticClass(), GET_MEMBER_NAME_CHECKED(UAbilitySystemTestAttributeSet, Mana)));
	const FGameplayAttribute MaxMana(FindFProperty<FProperty>(UAbilitySystemTestAttributeSet::StaticClass(), GET_MEMBER_NAME_CHECKED(UAbilitySystemTestAttributeSet, MaxMana)));
	RelevantAttributesToCapture.Add(FGameplayEffectAttributeCaptureDefinition(Mana, EGameplayEffectAttributeCaptureSource::Source, false));
	RelevantAttributesToCapture.Add(FGameplayEffectAttributeCaptureDefinition(MaxMana, EGameplayEffectAttributeCaptureSource::Target, true));
#if WITH_EDITORONLY_DATA
	InvalidScopedModifierAttributes.Add(FGameplayEffectAttributeCaptureDefinition(MaxMana, EGameplayEffectAttributeCaptureSource::Target, true));
#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITOR
bool UGameplayAbilitiesEditorTestTagMapOwner::CanEditChange(const FProperty* InProperty) const
{
	return Super::CanEditChange(InProperty) && InProperty->GetFName() != GET_MEMBER_NAME_CHECKED(UGameplayAbilitiesEditorTestTagMapOwner, LockedTagMap);
}
#endif // WITH_EDITOR

UGameplayAbilitiesEditorTestTagMapOwnerHolder::UGameplayAbilitiesEditorTestTagMapOwnerHolder()
{
	Owner = CreateDefaultSubobject<UGameplayAbilitiesEditorTestTagMapOwner>(TEXT("Owner"));
}

bool UGameplayAbilitiesEditorTestCueTranslator::bEnabledForTests = false;

void UGameplayAbilitiesEditorTestCueTranslator::GetTranslationNameSpawns(TArray<FGameplayCueTranslationNameSwap>& SwapList) const
{
	const auto AddRule = [&SwapList](const TCHAR* FromName, const TCHAR* ToName, bool bEnabled)
	{
		FGameplayCueTranslationNameSwap& Swap = SwapList.AddDefaulted_GetRef();
		Swap.FromName = FromName;
		Swap.ToNames.Add(ToName);
		Swap.EditorData.EditorDescription = *FString::Printf(TEXT("%s to %s"), FromName, ToName);
		Swap.EditorData.ToolTip = TEXT("Editor subsystem test rule");
		Swap.EditorData.Enabled = bEnabled;
	};
	AddRule(TEXT("GASEdTestHero"), TEXT("GASEdTestSteel"), true);
	AddRule(TEXT("GASEdTestSteel"), TEXT("GASEdTestElite"), true);
	AddRule(TEXT("GASEdTestHero"), TEXT("GASEdTestGhost"), true);
	AddRule(TEXT("GASEdTestHero"), TEXT("GASEdTestHidden"), false);
}

#if WITH_DEV_AUTOMATION_TESTS

#include "AbilitySystemGlobals.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameplayAbilitiesEditorSubsystem.h"
#include "GameplayCueManager.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponent.h"
#include "GameplayEffectComponents/AssetTagsGameplayEffectComponent.h"
#include "GameplayEffectComponents/BlockAbilityTagsGameplayEffectComponent.h"
#include "GameplayEffectComponents/ChanceToApplyGameplayEffectComponent.h"
#include "GameplayEffectComponents/TargetTagRequirementsGameplayEffectComponent.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "GameplayTagsManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "Sequencer/MovieSceneGameplayCueSections.h"
#include "Sequencer/MovieSceneGameplayCueTrack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::GameplayAbilitiesEditor::Tests
{
	bool IsPythonOnly(const UClass& Class, const TCHAR* FunctionName)
	{
		const UFunction* Function = Class.FindFunctionByName(FunctionName);
		return Function && Function->HasMetaData(TEXT("PythonCallable")) && !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable);
	}

	FGameplayAttribute GetTestAttribute(FName Name)
	{
		return FGameplayAttribute(FindFProperty<FProperty>(UAbilitySystemTestAttributeSet::StaticClass(), Name));
	}

	/** A transient Blueprint in a package of its own, so reruns before garbage collection do not collide. */
	UBlueprint* CreateTestBlueprint(UClass* ParentClass, UPackage*& OutPackage)
	{
		const FString Name = FString::Printf(TEXT("BP_EditorSubsystemTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		OutPackage = CreatePackage(*FString::Printf(TEXT("/Temp/GameplayAbilitiesEditorSubsystemTest/%s"), *Name));
		return FKismetEditorUtilities::CreateBlueprint(ParentClass, OutPackage, *Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	}

	UGameplayAbilitiesEditorSubsystem* GetSubsystem(FAutomationTestBase& Test)
	{
		UGameplayAbilitiesEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UGameplayAbilitiesEditorSubsystem>() : nullptr;
		if (Subsystem == nullptr)
		{
			Test.AddError(TEXT("The Gameplay Abilities editor subsystem exists"));
		}
		return Subsystem;
	}

	/** Runs a test on an undo buffer of its own, so the user's undo history is left untouched. Requires no editor transaction to be open. */
	struct FScopedUndoBuffer
	{
		FScopedUndoBuffer()
			: OriginalBuffer(GEditor->Trans.Get())
			, TestBuffer(MakeBuffer())
			, BufferGuard(GEditor->Trans, TestBuffer.Get())
		{
		}

		static UTransBuffer* MakeBuffer()
		{
			UTransBuffer* Buffer = NewObject<UTransBuffer>(GetTransientPackage());
			Buffer->Initialize(1024 * 1024);
			return Buffer;
		}

		// Keeps the original undo buffer referenced while the guard swaps it out.
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		TGuardValue<TObjectPtr<UTransactor>> BufferGuard;
	};

	/** Calls the subsystem as Python does: RaiseScriptError reports from inside a script frame only, which a direct C++ call does not have. */
	void ExpectScriptError(FAutomationTestBase& Test, const FString& Expected, TFunction<void()>&& Call)
	{
		Test.AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		const FString Raised = Capture.GetCapturedMessage();
		// The description must not repeat Expected: the expected message would match the failure itself and hide it.
		Test.TestTrue(FString::Printf(TEXT("Raised the expected script error (got '%s')"), *Raised), Raised.Contains(Expected));
	}

	void ExpectNoScriptError(FAutomationTestBase& Test, const TCHAR* What, TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		Test.TestEqual(What, Capture.GetCapturedMessage(), FString());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayAbilitiesEditorSubsystemAttributesTest, "System.AbilitySystem.EditorSubsystem.Attributes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayAbilitiesEditorSubsystemAttributesTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameplayAbilitiesEditor::Tests;

	UGameplayAbilitiesEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (Subsystem == nullptr)
	{
		return false;
	}
	for (const TCHAR* Name : { TEXT("MakeGameplayAttribute"), TEXT("GetGameplayAttributes"), TEXT("GetGameplayAttributeName"), TEXT("GetGameplayAttributeOwnerClass") })
	{
		TestTrue(FString::Printf(TEXT("%s is script-only"), Name), IsPythonOnly(*UGameplayAbilitiesEditorSubsystem::StaticClass(), Name));
	}

	const FGameplayAttribute Mana = Subsystem->MakeGameplayAttribute(UAbilitySystemTestAttributeSet::StaticClass(), TEXT("Mana"));
	TestTrue(TEXT("An attribute made from class and name is the attribute the picker makes"), Mana.IsValid() && Mana == GetTestAttribute(TEXT("Mana")));
	TestEqual(TEXT("Its name is filled in"), Mana.AttributeName, FString(TEXT("Mana")));
	TestEqual(TEXT("Its name reads back"), Subsystem->GetGameplayAttributeName(Mana), FString(TEXT("Mana")));
	TestTrue(TEXT("and its owner class"), Subsystem->GetGameplayAttributeOwnerClass(Mana) == UAbilitySystemTestAttributeSet::StaticClass());
	TestTrue(TEXT("A float attribute can be made too"), Subsystem->MakeGameplayAttribute(UAbilitySystemTestAttributeSet::StaticClass(), TEXT("MaxMana")) == GetTestAttribute(TEXT("MaxMana")));

	const TArray<FGameplayAttribute> Attributes = Subsystem->GetGameplayAttributes(UAbilitySystemTestAttributeSet::StaticClass());
	TestTrue(TEXT("The set's attributes are listed"), Attributes.Contains(GetTestAttribute(TEXT("Mana"))) && Attributes.Contains(GetTestAttribute(TEXT("Health"))));
	TestEqual(TEXT("An empty reference has no name"), Subsystem->GetGameplayAttributeName(FGameplayAttribute()), FString());
	TestNull(TEXT("and no owner class"), Subsystem->GetGameplayAttributeOwnerClass(FGameplayAttribute()));

	// A reference set from script can name a property of a struct, which has no owner class.
	const FGameplayAttribute StructMember(FindFProperty<FProperty>(FGameplayAttributeData::StaticStruct(), TEXT("BaseValue")));
	ExpectScriptError(*this, TEXT("GetGameplayAttributeOwnerClass: the attribute's property BaseValue belongs to GameplayAttributeData, not to a class"), [Subsystem, &StructMember, this]()
	{
		TestNull(TEXT("A struct member's owner class raises"), Subsystem->GetGameplayAttributeOwnerClass(StructMember));
	});

	ExpectScriptError(*this, TEXT("MakeGameplayAttribute: AbilitySystemTestAttributeSet has no attribute named 'NotAnAttribute'"), [Subsystem, this]()
	{
		TestFalse(TEXT("An unknown name raises"), Subsystem->MakeGameplayAttribute(UAbilitySystemTestAttributeSet::StaticClass(), TEXT("NotAnAttribute")).IsValid());
	});

	// Called from C++ rather than Python, a refusal is reported as an error with a script call stack.
	AddExpectedError(TEXT("needs an Attribute Set class, not None"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, 0);
	TestFalse(TEXT("No class raises"), Subsystem->MakeGameplayAttribute(nullptr, TEXT("Mana")).IsValid());
	TestTrue(TEXT("Listing no class raises"), Subsystem->GetGameplayAttributes(nullptr).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayAbilitiesEditorSubsystemComponentsTest, "System.AbilitySystem.EditorSubsystem.GameplayEffectComponents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayAbilitiesEditorSubsystemComponentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameplayAbilitiesEditor::Tests;

	UGameplayAbilitiesEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (Subsystem == nullptr)
	{
		return false;
	}
	for (const TCHAR* Name : { TEXT("GetGameplayEffectComponents"), TEXT("FindGameplayEffectComponent"), TEXT("AddGameplayEffectComponent"), TEXT("RemoveGameplayEffectComponent") })
	{
		TestTrue(FString::Printf(TEXT("%s is script-only"), Name), IsPythonOnly(*UGameplayAbilitiesEditorSubsystem::StaticClass(), Name));
	}

	// Every refused call below logs a script call stack.
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, 0);

	if (!TestFalse(TEXT("No editor transaction is open"), GEditor->Trans->IsActive()))
	{
		return false;
	}
	const FScopedUndoBuffer UndoBuffer;

	UPackage* Package = nullptr;
	TStrongObjectPtr<UBlueprint> Blueprint(CreateTestBlueprint(UGameplayEffect::StaticClass(), Package));
	if (!TestNotNull(TEXT("A Gameplay Effect Blueprint is created"), Blueprint.Get()))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Blueprint->MarkAsGarbage();
	};
	const int32 InitialCount = Subsystem->GetGameplayEffectComponents(Blueprint.Get()).Num();

	UGameplayEffectComponent* TargetTags = Subsystem->AddGameplayEffectComponent(Blueprint.Get(), UTargetTagsGameplayEffectComponent::StaticClass());
	const UObject* ClassDefaults = Blueprint->GeneratedClass->GetDefaultObject();
	TestTrue(TEXT("A component is added to the Blueprint's class defaults"), TargetTags && TargetTags->GetOuter() == ClassDefaults
		&& TargetTags->HasAnyFlags(RF_ArchetypeObject) && Subsystem->GetGameplayEffectComponents(Blueprint.Get()).Num() == InitialCount + 1);
	TestTrue(TEXT("Find returns it by its class"), Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UTargetTagsGameplayEffectComponent::StaticClass()) == TargetTags);
	TestTrue(TEXT("The class and the class defaults name the same effect"), Subsystem->FindGameplayEffectComponent(Blueprint->GeneratedClass, UTargetTagsGameplayEffectComponent::StaticClass()) == TargetTags
		&& Subsystem->FindGameplayEffectComponent(Blueprint->GeneratedClass->GetDefaultObject(), UTargetTagsGameplayEffectComponent::StaticClass()) == TargetTags);
	TestNull(TEXT("Find returns None for a class the effect does not have"), Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UChanceToApplyGameplayEffectComponent::StaticClass()));

	TestTrue(TEXT("Adding records a transaction to undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo removes the added component"), Subsystem->GetGameplayEffectComponents(Blueprint.Get()).Num(), InitialCount);
	TestTrue(TEXT("and to redo"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo adds it back"), Subsystem->GetGameplayEffectComponents(Blueprint.Get()).Num(), InitialCount + 1);

	UGameplayEffectComponent* Chance = Subsystem->AddGameplayEffectComponent(Blueprint.Get(), UChanceToApplyGameplayEffectComponent::StaticClass());
	Subsystem->RemoveGameplayEffectComponent(Blueprint.Get(), Chance);
	TestFalse(TEXT("Remove removes the component"), Subsystem->GetGameplayEffectComponents(Blueprint.Get()).Contains(Chance));
	TestTrue(TEXT("Removing records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the removed component"), Subsystem->GetGameplayEffectComponents(Blueprint.Get()).Contains(Chance));

	FKismetEditorUtilities::CompileBlueprint(Blueprint.Get());
	const TArray<UGameplayEffectComponent*> AfterCompile = Subsystem->GetGameplayEffectComponents(Blueprint.Get());
	TestTrue(TEXT("The components survive a compile"), AfterCompile.Num() == InitialCount + 2
		&& Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UTargetTagsGameplayEffectComponent::StaticClass()) != nullptr
		&& Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UChanceToApplyGameplayEffectComponent::StaticClass()) != nullptr);

	// A child Blueprint inherits the components; it cannot remove one (compiling would add it back), and a parent's new component reaches it.
	UPackage* ChildPackage = nullptr;
	TStrongObjectPtr<UBlueprint> Child(CreateTestBlueprint(Blueprint->GeneratedClass, ChildPackage));
	if (TestNotNull(TEXT("A child Gameplay Effect Blueprint is created"), Child.Get()))
	{
		ON_SCOPE_EXIT
		{
			Child->MarkAsGarbage();
		};
		UGameplayEffectComponent* InheritedTargetTags = Subsystem->FindGameplayEffectComponent(Child.Get(), UTargetTagsGameplayEffectComponent::StaticClass());
		TestTrue(TEXT("The child inherits the parent's components"), InheritedTargetTags != nullptr
			&& Subsystem->GetGameplayEffectComponents(Child.Get()).Num() == AfterCompile.Num());
		AddExpectedError(TEXT("is inherited from"), EAutomationExpectedErrorFlags::Contains, 1);
		Subsystem->RemoveGameplayEffectComponent(Child.Get(), InheritedTargetTags);
		TestEqual(TEXT("Removing an inherited component from the child is refused"), Subsystem->GetGameplayEffectComponents(Child.Get()).Num(), AfterCompile.Num());

		// A plain object of the Blueprint's class is not fixed up on compile, so a component it got from its class can be removed.
		TStrongObjectPtr<UGameplayEffect> Instance(NewObject<UGameplayEffect>(GetTransientPackage(), Blueprint->GeneratedClass, NAME_None, RF_Transactional));
		UGameplayEffectComponent* InstanceTargetTags = Subsystem->FindGameplayEffectComponent(Instance.Get(), UTargetTagsGameplayEffectComponent::StaticClass());
		Subsystem->RemoveGameplayEffectComponent(Instance.Get(), InstanceTargetTags);
		TestTrue(TEXT("A Gameplay Effect object can remove a component it got from its class"), InstanceTargetTags != nullptr
			&& !Subsystem->GetGameplayEffectComponents(Instance.Get()).Contains(InstanceTargetTags));

		// A component the child added and removed again stays alive for undo under its name. Names are unique per outer only, so the parent's
		// next component of that class would get the same name; it must get one the child does not use, or undo would mix the two up.
		UGameplayEffectComponent* ChildOwnBlockTags = Subsystem->AddGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass());
		Subsystem->RemoveGameplayEffectComponent(Child.Get(), ChildOwnBlockTags);

		const UGameplayEffectComponent* ParentBlockTags = Subsystem->AddGameplayEffectComponent(Blueprint.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass());
		const UGameplayEffectComponent* ChildBlockTags = Subsystem->FindGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass());
		TestTrue(TEXT("As with the details panel, a child whose components match the parent's gets the parent's new component at once, based on it"),
			ChildBlockTags != nullptr && ChildBlockTags != ParentBlockTags && ChildBlockTags->GetArchetype() == ParentBlockTags);
		TestTrue(TEXT("The copy does not take the place or the name of the child's earlier component"), ChildOwnBlockTags != nullptr && ChildBlockTags != nullptr && ChildBlockTags != ChildOwnBlockTags
			&& ChildBlockTags->GetFName() != ChildOwnBlockTags->GetFName());
		TestNull(TEXT("A Gameplay Effect object whose components differ does not"), Subsystem->FindGameplayEffectComponent(Instance.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()));
		TestTrue(TEXT("Adding to the parent records a transaction to undo"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo takes the component from the parent and the child"),
			Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) == nullptr
			&& Subsystem->FindGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) == nullptr);
		TestTrue(TEXT("Undoing the child's own removal gives it back the component it held"), GEditor->UndoTransaction()
			&& Subsystem->GetGameplayEffectComponents(Child.Get()).Contains(ChildOwnBlockTags));
		TestTrue(TEXT("The child's removal can be redone"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redoing the parent's addition after the removal restores the copy"), GEditor->RedoTransaction()
			&& !Subsystem->GetGameplayEffectComponents(Child.Get()).Contains(ChildOwnBlockTags)
			&& Subsystem->FindGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) == ChildBlockTags);
		FKismetEditorUtilities::CompileBlueprint(Blueprint.Get());
		TestNotNull(TEXT("The child still has the parent's new component after the parent compiles"),
			Subsystem->FindGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()));

		// As with the details panel, removing a parent's component removes it from the loaded children whose components still match the parent's.
		UPackage* ChangedChildPackage = nullptr;
		TStrongObjectPtr<UBlueprint> ChangedChild(CreateTestBlueprint(Blueprint->GeneratedClass, ChangedChildPackage));
		if (TestNotNull(TEXT("A second child Gameplay Effect Blueprint is created"), ChangedChild.Get()))
		{
			ON_SCOPE_EXIT
			{
				ChangedChild->MarkAsGarbage();
			};
			const UGameplayEffectComponent* ChangedChildOwn = Subsystem->AddGameplayEffectComponent(ChangedChild.Get(), UAssetTagsGameplayEffectComponent::StaticClass());
			TestTrue(TEXT("The second child inherits the parent's new component and adds one of its own"), ChangedChildOwn != nullptr
				&& Subsystem->FindGameplayEffectComponent(ChangedChild.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) != nullptr);

			// Compiling rebuilt the parent's class defaults, so find the component again.
			Subsystem->RemoveGameplayEffectComponent(Blueprint.Get(), Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()));
			TestNull(TEXT("The parent no longer has the removed component"), Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()));
			TestTrue(TEXT("A child whose components matched the parent's loses it too, and keeps the others"),
				Subsystem->FindGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) == nullptr
				&& Subsystem->GetGameplayEffectComponents(Child.Get()).Num() == AfterCompile.Num());
			TestNotNull(TEXT("A child with components of its own keeps it as its own"),
				Subsystem->FindGameplayEffectComponent(ChangedChild.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()));

			TestTrue(TEXT("Removing from the parent records a transaction to undo"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo gives the parent and the matching child the component back"),
				Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) != nullptr
				&& Subsystem->FindGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) != nullptr);

			// A child whose components differ is not given the new component, but a component it added and removed earlier must not hold the
			// new component's name either, or compiling the parent would hand the child that old component back as the inherited one.
			UGameplayEffectComponent* ChangedChildRemoved = Subsystem->AddGameplayEffectComponent(ChangedChild.Get(), UTargetTagRequirementsGameplayEffectComponent::StaticClass());
			Subsystem->RemoveGameplayEffectComponent(ChangedChild.Get(), ChangedChildRemoved);

			// Replacing a component without compiling in between: the add reaches the matching child, so the remove still does.
			const UGameplayEffectComponent* ParentRequirements = Subsystem->AddGameplayEffectComponent(Blueprint.Get(), UTargetTagRequirementsGameplayEffectComponent::StaticClass());
			TestTrue(TEXT("The parent's new component does not take the name of a component a non-matching child removed"), ParentRequirements != nullptr
				&& ChangedChildRemoved != nullptr && ParentRequirements->GetFName() != ChangedChildRemoved->GetFName());
			Subsystem->RemoveGameplayEffectComponent(Blueprint.Get(), Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()));
			TestTrue(TEXT("Replacing a parent's component replaces it in the matching child"),
				Subsystem->FindGameplayEffectComponent(Child.Get(), UTargetTagRequirementsGameplayEffectComponent::StaticClass()) != nullptr
				&& Subsystem->FindGameplayEffectComponent(Child.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) == nullptr);
			TestNull(TEXT("A child with components of its own does not get the new one"),
				Subsystem->FindGameplayEffectComponent(ChangedChild.Get(), UTargetTagRequirementsGameplayEffectComponent::StaticClass()));

			// The parent no longer lists the removed component, so the child that kept it owns it and can remove it.
			UGameplayEffectComponent* OwnBlockTags = Subsystem->FindGameplayEffectComponent(ChangedChild.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass());
			Subsystem->RemoveGameplayEffectComponent(ChangedChild.Get(), OwnBlockTags);
			TestTrue(TEXT("A child can remove a component its parent no longer lists"), OwnBlockTags != nullptr
				&& Subsystem->FindGameplayEffectComponent(ChangedChild.Get(), UBlockAbilityTagsGameplayEffectComponent::StaticClass()) == nullptr);
		}
	}

	// A native class's defaults are refused: every Gameplay Effect Blueprint deriving from it would inherit the change on compile.
	const UGameplayEffect* NativeDefaults = GetDefault<UGameplayEffect>();
	const int32 NativeComponentCount = Subsystem->GetGameplayEffectComponents(UGameplayEffect::StaticClass()).Num();
	ExpectScriptError(*this, TEXT("AddGameplayEffectComponent: Default__GameplayEffect is the class defaults of the native class GameplayEffect"), [Subsystem, this]()
	{
		TestNull(TEXT("Adding to a native class raises"), Subsystem->AddGameplayEffectComponent(UGameplayEffect::StaticClass(), UTargetTagsGameplayEffectComponent::StaticClass()));
	});
	ExpectScriptError(*this, TEXT("RemoveGameplayEffectComponent: Default__GameplayEffect is the class defaults of the native class GameplayEffect"), [Subsystem, NativeDefaults]()
	{
		Subsystem->RemoveGameplayEffectComponent(const_cast<UGameplayEffect*>(NativeDefaults), nullptr);
	});
	TestEqual(TEXT("A native class's components are left as they were"), Subsystem->GetGameplayEffectComponents(UGameplayEffect::StaticClass()).Num(), NativeComponentCount);
	ExpectNoScriptError(*this, TEXT("Reading a native class's components is allowed"), [Subsystem, this]()
	{
		TestNull(TEXT("The native class has no such component"), Subsystem->FindGameplayEffectComponent(UGameplayEffect::StaticClass(), UTargetTagsGameplayEffectComponent::StaticClass()));
	});

	// The tags an effect grants are cached from its components; removing a component must drop them.
	const FGameplayTag GrantedTag = FGameplayTag::RequestGameplayTag(TEXT("Tests.GenericTag"), false);
	if (GrantedTag.IsValid())
	{
		TStrongObjectPtr<UGameplayEffect> TaggedEffect(NewObject<UGameplayEffect>(GetTransientPackage(), NAME_None, RF_Transactional));
		UTargetTagsGameplayEffectComponent* Granting = Cast<UTargetTagsGameplayEffectComponent>(
			Subsystem->AddGameplayEffectComponent(TaggedEffect.Get(), UTargetTagsGameplayEffectComponent::StaticClass()));
		if (Granting)
		{
			FInheritedTagContainer TagChanges;
			TagChanges.AddTag(GrantedTag);
			Granting->SetAndApplyTargetTagChanges(TagChanges);
		}
		TestTrue(TEXT("A Target Tags component's tag is granted"), TaggedEffect->GetGrantedTags().HasTagExact(GrantedTag));
		Subsystem->RemoveGameplayEffectComponent(TaggedEffect.Get(), Granting);
		TestFalse(TEXT("Removing the component drops its granted tag"), TaggedEffect->GetGrantedTags().HasTagExact(GrantedTag));
	}
	else
	{
		AddError(TEXT("The test tag Tests.GenericTag exists"));
	}

	TStrongObjectPtr<UGameplayEffect> OtherEffect(NewObject<UGameplayEffect>(GetTransientPackage(), NAME_None, RF_Transactional));
	AddExpectedError(TEXT("AddGameplayEffectComponent needs a Gameplay Effect component class that can be instanced"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("needs a Gameplay Effect (a Gameplay Effect Blueprint"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedError(TEXT("is not a component of"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedError(TEXT("FindGameplayEffectComponent needs a Gameplay Effect component class, not None"), EAutomationExpectedErrorFlags::Contains, 1);
	TestNull(TEXT("An abstract component class raises"), Subsystem->AddGameplayEffectComponent(OtherEffect.Get(), UGameplayEffectComponent::StaticClass()));
	TestNull(TEXT("No component class raises"), Subsystem->AddGameplayEffectComponent(OtherEffect.Get(), nullptr));
	TestNull(TEXT("A non-effect object raises"), Subsystem->AddGameplayEffectComponent(Package, UTargetTagsGameplayEffectComponent::StaticClass()));
	TestTrue(TEXT("No effect raises"), Subsystem->GetGameplayEffectComponents(nullptr).IsEmpty());
	Subsystem->RemoveGameplayEffectComponent(OtherEffect.Get(), Subsystem->FindGameplayEffectComponent(Blueprint.Get(), UTargetTagsGameplayEffectComponent::StaticClass()));
	Subsystem->RemoveGameplayEffectComponent(OtherEffect.Get(), nullptr);
	TestNull(TEXT("Find with no class raises"), Subsystem->FindGameplayEffectComponent(OtherEffect.Get(), nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayAbilitiesEditorSubsystemScopedModifiersTest, "System.AbilitySystem.EditorSubsystem.ScopedModifiers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayAbilitiesEditorSubsystemScopedModifiersTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameplayAbilitiesEditor::Tests;

	UGameplayAbilitiesEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (Subsystem == nullptr)
	{
		return false;
	}
	for (const TCHAR* Name : { TEXT("GetScopedModifierCaptureOptions"), TEXT("GetScopedModifierTemporaryVariableOptions"), TEXT("SetScopedModifierCapturedAttribute"), TEXT("SetScopedModifierTemporaryVariable") })
	{
		TestTrue(FString::Printf(TEXT("%s is script-only"), Name), IsPythonOnly(*UGameplayAbilitiesEditorSubsystem::StaticClass(), Name));
	}

	// Defined by the Gameplay Abilities runtime tests; editor modules cannot define native tags.
	const FGameplayTag TAG_TestTemporaryVariable = FGameplayTag::RequestGameplayTag(TEXT("Tests.GenericTag"), false);
	if (!TAG_TestTemporaryVariable.IsValid())
	{
		AddError(TEXT("The test tag Tests.GenericTag exists"));
		return false;
	}
	if (!TestFalse(TEXT("No editor transaction is open"), GEditor->Trans->IsActive()))
	{
		return false;
	}
	const FScopedUndoBuffer UndoBuffer;

	UGameplayAbilitiesEditorTestExecution* ExecutionDefaults = GetMutableDefault<UGameplayAbilitiesEditorTestExecution>();
	ExecutionDefaults->SetTemporaryVariables(FGameplayTagContainer(TAG_TestTemporaryVariable));
	ON_SCOPE_EXIT
	{
		ExecutionDefaults->SetTemporaryVariables(FGameplayTagContainer());
	};

	TStrongObjectPtr<UGameplayEffect> Effect(NewObject<UGameplayEffect>(GetTransientPackage(), NAME_None, RF_Transactional));
	FGameplayEffectExecutionDefinition& Execution = Effect->Executions.AddDefaulted_GetRef();
	Execution.CalculationClass = UGameplayAbilitiesEditorTestExecution::StaticClass();
	Execution.CalculationModifiers.AddDefaulted();
	Effect->Executions.AddDefaulted();

	const FGameplayAttribute Mana = GetTestAttribute(TEXT("Mana"));
	const FGameplayAttribute MaxMana = GetTestAttribute(TEXT("MaxMana"));
	const TArray<FGameplayEffectAttributeCaptureDefinition> Captures = Subsystem->GetScopedModifierCaptureOptions(Effect.Get(), 0);
	if (Captures.Num() != 1)
	{
		AddError(FString::Printf(TEXT("Expected one capture offered for scoped modifiers, got %d"), Captures.Num()));
		return false;
	}
	TestTrue(TEXT("The calculation's captures are offered, without the one hidden from scoped modifiers"),
		Captures[0] == FGameplayEffectAttributeCaptureDefinition(Mana, EGameplayEffectAttributeCaptureSource::Source, false));
	TestTrue(TEXT("Its temporary variables are offered"), Subsystem->GetScopedModifierTemporaryVariableOptions(Effect.Get(), 0).HasTagExact(TAG_TestTemporaryVariable));

	const auto GetModifier = [&Effect]() -> const FGameplayEffectExecutionScopedModifierInfo& { return Effect->Executions[0].CalculationModifiers[0]; };
	Subsystem->SetScopedModifierTemporaryVariable(Effect.Get(), 0, 0, TAG_TestTemporaryVariable);
	TestTrue(TEXT("A temporary variable backs the scoped modifier"), GetModifier().AggregatorType == EGameplayEffectScopedModifierAggregatorType::Transient
		&& GetModifier().TransientAggregatorIdentifier == TAG_TestTemporaryVariable && GetModifier().CapturedAttribute == FGameplayEffectAttributeCaptureDefinition());

	Subsystem->SetScopedModifierCapturedAttribute(Effect.Get(), 0, 0, Mana, EGameplayEffectAttributeCaptureSource::Source, false);
	TestTrue(TEXT("An offered capture backs the scoped modifier, replacing the temporary variable"), GetModifier().AggregatorType == EGameplayEffectScopedModifierAggregatorType::CapturedAttributeBacked
		&& GetModifier().CapturedAttribute == Captures[0] && !GetModifier().TransientAggregatorIdentifier.IsValid());

	TestTrue(TEXT("Setting the backing data records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the temporary variable"), Effect->Executions[0].CalculationModifiers[0].AggregatorType == EGameplayEffectScopedModifierAggregatorType::Transient
		&& Effect->Executions[0].CalculationModifiers[0].TransientAggregatorIdentifier == TAG_TestTemporaryVariable);

	// A reference made with import_text has no name; the capture stored is the calculation's own, as the backing data list stores it.
	FGameplayAttribute UnnamedMana = Mana;
	UnnamedMana.AttributeName.Empty();
	Subsystem->SetScopedModifierCapturedAttribute(Effect.Get(), 0, 0, UnnamedMana, EGameplayEffectAttributeCaptureSource::Source, false);
	TestEqual(TEXT("The stored capture is the calculation's, with the attribute's name"), GetModifier().CapturedAttribute.AttributeToCapture.AttributeName, FString(TEXT("Mana")));
	TestTrue(TEXT("Setting it records a transaction to undo"), GEditor->UndoTransaction());

	AddExpectedError(TEXT("is not a capture GameplayAbilitiesEditorTestExecution offers"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedError(TEXT("is not a temporary variable"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("ExecutionIndex 5 is outside the 2 executions"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("ModifierIndex 3 is outside the 1 scoped modifiers"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("has no Calculation Class"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, 0);
	Subsystem->SetScopedModifierCapturedAttribute(Effect.Get(), 0, 0, MaxMana, EGameplayEffectAttributeCaptureSource::Target, true);
	Subsystem->SetScopedModifierCapturedAttribute(Effect.Get(), 0, 0, Mana, EGameplayEffectAttributeCaptureSource::Target, false);
	Subsystem->SetScopedModifierTemporaryVariable(Effect.Get(), 0, 0, FGameplayTag());
	Subsystem->SetScopedModifierTemporaryVariable(Effect.Get(), 5, 0, TAG_TestTemporaryVariable);
	Subsystem->SetScopedModifierTemporaryVariable(Effect.Get(), 0, 3, TAG_TestTemporaryVariable);
	TestTrue(TEXT("An execution without a calculation offers nothing"), Subsystem->GetScopedModifierCaptureOptions(Effect.Get(), 1).IsEmpty());
	TestTrue(TEXT("Refused choices leave the scoped modifier as it was"), Effect->Executions[0].CalculationModifiers[0].AggregatorType == EGameplayEffectScopedModifierAggregatorType::Transient);

	// A native class's defaults are refused before anything else is checked: loaded Gameplay Effects inheriting its executions would get the change.
	ExpectScriptError(*this, TEXT("SetScopedModifierCapturedAttribute: Default__GameplayEffect is the class defaults of the native class GameplayEffect"), [Subsystem, &Mana]()
	{
		Subsystem->SetScopedModifierCapturedAttribute(UGameplayEffect::StaticClass(), 0, 0, Mana, EGameplayEffectAttributeCaptureSource::Source, false);
	});
	ExpectScriptError(*this, TEXT("SetScopedModifierTemporaryVariable: Default__GameplayEffect is the class defaults of the native class GameplayEffect"), [Subsystem, &TAG_TestTemporaryVariable]()
	{
		Subsystem->SetScopedModifierTemporaryVariable(GetMutableDefault<UGameplayEffect>(), 0, 0, TAG_TestTemporaryVariable);
	});

	// A change to a parent Blueprint's class defaults reaches a loaded child Gameplay Effect that inherits the executions.
	UPackage* ParentPackage = nullptr;
	UPackage* ChildPackage = nullptr;
	TStrongObjectPtr<UBlueprint> Parent(CreateTestBlueprint(UGameplayEffect::StaticClass(), ParentPackage));
	if (!TestNotNull(TEXT("A parent Gameplay Effect Blueprint is created"), Parent.Get()))
	{
		return false;
	}
	UGameplayEffect* ParentDefaults = Parent->GeneratedClass->GetDefaultObject<UGameplayEffect>();
	FGameplayEffectExecutionDefinition& ParentExecution = ParentDefaults->Executions.AddDefaulted_GetRef();
	ParentExecution.CalculationClass = UGameplayAbilitiesEditorTestExecution::StaticClass();
	ParentExecution.CalculationModifiers.AddDefaulted();
	TStrongObjectPtr<UBlueprint> Child(CreateTestBlueprint(Parent->GeneratedClass, ChildPackage));
	ON_SCOPE_EXIT
	{
		Parent->MarkAsGarbage();
		if (Child)
		{
			Child->MarkAsGarbage();
		}
	};
	if (!TestNotNull(TEXT("A child Gameplay Effect Blueprint is created"), Child.Get()))
	{
		return false;
	}
	const UGameplayEffect* ChildDefaults = Child->GeneratedClass->GetDefaultObject<UGameplayEffect>();
	TestTrue(TEXT("The child inherits the execution"), ChildDefaults->Executions.Num() == 1 && ChildDefaults->Executions[0].CalculationModifiers.Num() == 1);
	Subsystem->SetScopedModifierCapturedAttribute(Parent.Get(), 0, 0, Mana, EGameplayEffectAttributeCaptureSource::Source, false);
	TestTrue(TEXT("The parent's class defaults get the new backing data"), ParentDefaults->Executions[0].CalculationModifiers[0].CapturedAttribute == Captures[0]);
	TestTrue(TEXT("The child gets the parent's new backing data"), ChildDefaults->Executions.Num() == 1 && ChildDefaults->Executions[0].CalculationModifiers.Num() == 1
		&& ChildDefaults->Executions[0].CalculationModifiers[0].CapturedAttribute == Captures[0]);
	TestTrue(TEXT("Setting a parent's backing data records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the parent and the child"), ParentDefaults->Executions[0].CalculationModifiers[0].CapturedAttribute == FGameplayEffectAttributeCaptureDefinition()
		&& ChildDefaults->Executions[0].CalculationModifiers[0].CapturedAttribute == FGameplayEffectAttributeCaptureDefinition());

	// A child whose executions differ from the parent's keeps its own.
	UGameplayEffect* MutableChildDefaults = Child->GeneratedClass->GetDefaultObject<UGameplayEffect>();
	MutableChildDefaults->Executions[0].CalculationModifiers.AddDefaulted();
	Subsystem->SetScopedModifierTemporaryVariable(Parent.Get(), 0, 0, TAG_TestTemporaryVariable);
	TestTrue(TEXT("A child whose executions differ does not get the parent's change"), ParentDefaults->Executions[0].CalculationModifiers[0].TransientAggregatorIdentifier == TAG_TestTemporaryVariable
		&& !ChildDefaults->Executions[0].CalculationModifiers[0].TransientAggregatorIdentifier.IsValid());

	// The undo buffer drops a transaction that changed nothing, but an edit would still dirty the Blueprint's package.
	ParentPackage->SetDirtyFlag(false);
	Subsystem->SetScopedModifierTemporaryVariable(Parent.Get(), 0, 0, TAG_TestTemporaryVariable);
	TestFalse(TEXT("Setting the backing data it already has leaves the package clean"), ParentPackage->IsDirty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayAbilitiesEditorSubsystemCueTranslationsTest, "System.AbilitySystem.EditorSubsystem.GameplayCueTranslations",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayAbilitiesEditorSubsystemCueTranslationsTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameplayAbilitiesEditor::Tests;

	UGameplayAbilitiesEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (Subsystem == nullptr)
	{
		return false;
	}
	TestTrue(TEXT("GetGameplayCueTranslations is script-only"), IsPythonOnly(*UGameplayAbilitiesEditorSubsystem::StaticClass(), TEXT("GetGameplayCueTranslations")));

	const FName HeroName(TEXT("GameplayCue.GASEdTest.GASEdTestHero.Burst"));
	const FName SteelName(TEXT("GameplayCue.GASEdTest.GASEdTestSteel.Burst"));
	const FName EliteName(TEXT("GameplayCue.GASEdTest.GASEdTestElite.Burst"));
	const FName GhostName(TEXT("GameplayCue.GASEdTest.GASEdTestGhost.Burst"));
	UGameplayTagsManager& TagManager = UGameplayTagsManager::Get();
	const FGameplayTag HeroTag = TagManager.AddNativeGameplayTag(HeroName, TEXT("Gameplay Abilities editor subsystem test"));
	TagManager.AddNativeGameplayTag(SteelName, TEXT("Gameplay Abilities editor subsystem test"));
	TagManager.AddNativeGameplayTag(EliteName, TEXT("Gameplay Abilities editor subsystem test"));
	if (!TestTrue(TEXT("The test cue tags were added"), FGameplayTag::RequestGameplayTag(HeroName, false).IsValid()
		&& FGameplayTag::RequestGameplayTag(SteelName, false).IsValid() && FGameplayTag::RequestGameplayTag(EliteName, false).IsValid()))
	{
		return false;
	}

	UGameplayAbilitiesEditorTestCueTranslator::bEnabledForTests = true;
	ON_SCOPE_EXIT
	{
		UGameplayAbilitiesEditorTestCueTranslator::bEnabledForTests = false;
		if (UGameplayCueManager* CueManager = UAbilitySystemGlobals::Get().GetGameplayCueManager())
		{
			CueManager->TranslationManager.BuildTagTranslationTable();
		}
	};

	// The project's own translators may translate the test tags too; only the test translator's translations are checked.
	const auto GetTestTranslations = [Subsystem, &HeroTag](bool bIncludePossibleTags)
	{
		TArray<FGameplayCueTranslationInfo> Translations = Subsystem->GetGameplayCueTranslations(HeroTag, bIncludePossibleTags);
		Translations.RemoveAll([](const FGameplayCueTranslationInfo& Translation) { return Translation.TranslatorClass != UGameplayAbilitiesEditorTestCueTranslator::StaticClass(); });
		return Translations;
	};
	const auto FindTranslation = [](const TArray<FGameplayCueTranslationInfo>& Translations, FName TagName)
	{
		return Translations.FindByPredicate([TagName](const FGameplayCueTranslationInfo& Translation) { return Translation.TranslatedTagName == TagName; });
	};

	const TArray<FGameplayCueTranslationInfo> Existing = GetTestTranslations(false);
	const FGameplayCueTranslationInfo* Steel = FindTranslation(Existing, SteelName);
	TestTrue(TEXT("A translation into an existing tag is listed, with the rule that makes it"), Steel && Steel->ParentTagName == HeroName && Steel->bTagExists
		&& Steel->Description == TEXT("GASEdTestHero to GASEdTestSteel") && Steel->ToolTip == TEXT("Editor subsystem test rule"));
	const FGameplayCueTranslationInfo* Elite = FindTranslation(Existing, EliteName);
	TestTrue(TEXT("The translated tag's own translation is listed, under it"), Elite && Elite->ParentTagName == SteelName && Elite->bTagExists
		&& Elite->Description == TEXT("GASEdTestSteel to GASEdTestElite"));
	TestEqual(TEXT("Translations into tags that do not exist are left out by default"), Existing.Num(), 2);

	const TArray<FGameplayCueTranslationInfo> Possible = GetTestTranslations(true);
	const FGameplayCueTranslationInfo* Ghost = FindTranslation(Possible, GhostName);
	TestTrue(TEXT("With possible tags, a translation into a tag that does not exist is listed"),
		Ghost && Ghost->ParentTagName == HeroName && !Ghost->bTagExists && Ghost->Description == TEXT("GASEdTestHero to GASEdTestGhost"));
	TestNull(TEXT("As in the editor, a rule its translator marks as disabled translates nothing"),
		FindTranslation(Possible, FName(TEXT("GameplayCue.GASEdTest.GASEdTestHidden.Burst"))));
	TestEqual(TEXT("as well as the translations into existing tags"), Possible.Num(), 3);

	TArray<FGameplayCueTranslationEditorInfo> RuntimeTranslations;
	UAbilitySystemGlobals::Get().GetGameplayCueManager()->TranslationManager.GetTranslatedTags(HeroName, RuntimeTranslations);
	TestFalse(TEXT("The table of possible tags is not left for the game to translate with"), RuntimeTranslations.ContainsByPredicate(
		[&GhostName](const FGameplayCueTranslationEditorInfo& Translation) { return Translation.GameplayTagName == GhostName; }));

	// Defined by the Gameplay Abilities runtime tests; editor modules cannot define native tags.
	const FGameplayTag NonCueTag = FGameplayTag::RequestGameplayTag(TEXT("Tests.GenericTag"), false);
	if (TestTrue(TEXT("The test tag Tests.GenericTag exists"), NonCueTag.IsValid()))
	{
		ExpectScriptError(*this, TEXT("GetGameplayCueTranslations needs a gameplay cue tag (one under GameplayCue); got 'Tests.GenericTag'"), [Subsystem, &NonCueTag, this]()
		{
			TestTrue(TEXT("A tag outside GameplayCue raises"), Subsystem->GetGameplayCueTranslations(NonCueTag).IsEmpty());
		});
	}
	ExpectScriptError(*this, TEXT("GetGameplayCueTranslations needs a gameplay cue tag (one under GameplayCue); got 'None'"), [Subsystem, this]()
	{
		TestTrue(TEXT("An empty tag raises"), Subsystem->GetGameplayCueTranslations(FGameplayTag()).IsEmpty());
	});

	UGameplayAbilitiesEditorTestCueTranslator::bEnabledForTests = false;
	TestTrue(TEXT("A disabled translator's rules translate nothing"), GetTestTranslations(true).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayAbilitiesEditorSubsystemTagPropertyMapTest, "System.AbilitySystem.EditorSubsystem.GameplayTagBlueprintPropertyMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayAbilitiesEditorSubsystemTagPropertyMapTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameplayAbilitiesEditor::Tests;

	UGameplayAbilitiesEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (Subsystem == nullptr)
	{
		return false;
	}
	for (const TCHAR* Name : { TEXT("GetGameplayTagPropertyMappings"), TEXT("GetGameplayTagPropertyMappingOptions"), TEXT("AddGameplayTagPropertyMapping"), TEXT("RemoveGameplayTagPropertyMapping") })
	{
		TestTrue(FString::Printf(TEXT("%s is script-only"), Name), IsPythonOnly(*UGameplayAbilitiesEditorSubsystem::StaticClass(), Name));
	}

	// Defined by the Gameplay Abilities runtime tests; editor modules cannot define native tags.
	const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(TEXT("Tests.GenericTag"), false);
	const FGameplayTag OtherTag = FGameplayTag::RequestGameplayTag(TEXT("Tests.GenericTag.One"), false);
	if (!TestTrue(TEXT("The test tags Tests.GenericTag and Tests.GenericTag.One exist"), Tag.IsValid() && OtherTag.IsValid()))
	{
		return false;
	}
	if (!TestFalse(TEXT("No editor transaction is open"), GEditor->Trans->IsActive()))
	{
		return false;
	}
	const FScopedUndoBuffer UndoBuffer;

	// A Blueprint deriving from the map's owner declares a variable of each type the map can and cannot update.
	UPackage* Package = nullptr;
	TStrongObjectPtr<UBlueprint> Blueprint(CreateTestBlueprint(UGameplayAbilitiesEditorTestTagMapOwner::StaticClass(), Package));
	if (!TestNotNull(TEXT("A Blueprint owning the property maps is created"), Blueprint.Get()))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Blueprint->MarkAsGarbage();
	};
	const auto AddVariable = [&Blueprint](const TCHAR* Name, FName Category, FName SubCategory)
	{
		FEdGraphPinType PinType;
		PinType.PinCategory = Category;
		PinType.PinSubCategory = SubCategory;
		return FBlueprintEditorUtils::AddMemberVariable(Blueprint.Get(), Name, PinType);
	};
	const bool bAddedVariables = AddVariable(TEXT("IsHit"), UEdGraphSchema_K2::PC_Boolean, NAME_None)
		&& AddVariable(TEXT("HitCount"), UEdGraphSchema_K2::PC_Int, NAME_None)
		&& AddVariable(TEXT("HitFloat"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Float)
		&& AddVariable(TEXT("HitDouble"), UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double)
		&& AddVariable(TEXT("Label"), UEdGraphSchema_K2::PC_String, NAME_None);
	if (!TestTrue(TEXT("The Blueprint's variables are added"), bAddedVariables))
	{
		return false;
	}
	FKismetEditorUtilities::CompileBlueprint(Blueprint.Get());

	const FName TagMap = GET_MEMBER_NAME_CHECKED(UGameplayAbilitiesEditorTestTagMapOwner, TagMap);
	UGameplayAbilitiesEditorTestTagMapOwner* ClassDefaults = Blueprint->GeneratedClass->GetDefaultObject<UGameplayAbilitiesEditorTestTagMapOwner>();
	TestTrue(TEXT("A new map has no entries"), Subsystem->GetGameplayTagPropertyMappings(Blueprint.Get(), TagMap).IsEmpty());
	TestTrue(TEXT("The choices are the Blueprint's bool, integer and float variables, sorted"),
		Subsystem->GetGameplayTagPropertyMappingOptions(Blueprint.Get(), TagMap) == TArray<FName>({ TEXT("HitCount"), TEXT("HitFloat"), TEXT("IsHit") }));
	TestTrue(TEXT("A native class declares no choices"), Subsystem->GetGameplayTagPropertyMappingOptions(UGameplayAbilitiesEditorTestTagMapOwner::StaticClass(), TagMap).IsEmpty());

	// Objects of the Blueprint's class: one whose map matches the class defaults', and one with an entry of its own.
	TStrongObjectPtr<UGameplayAbilitiesEditorTestTagMapOwner> MatchingInstance(NewObject<UGameplayAbilitiesEditorTestTagMapOwner>(GetTransientPackage(), Blueprint->GeneratedClass, NAME_None, RF_Transactional));
	TStrongObjectPtr<UGameplayAbilitiesEditorTestTagMapOwner> ChangedInstance(NewObject<UGameplayAbilitiesEditorTestTagMapOwner>(GetTransientPackage(), Blueprint->GeneratedClass, NAME_None, RF_Transactional));
	TestEqual(TEXT("An object's own map can get an entry"), Subsystem->AddGameplayTagPropertyMapping(ChangedInstance.Get(), TagMap, OtherTag, TEXT("HitCount")), 0);

	TestEqual(TEXT("The first entry added is at index 0"), Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), TagMap, Tag, TEXT("IsHit")), 0);
	const TArray<FGameplayTagPropertyMappingInfo> Mappings = Subsystem->GetGameplayTagPropertyMappings(Blueprint.Get(), TagMap);
	TestTrue(TEXT("The entry maps the tag to the property"), Mappings.Num() == 1 && Mappings[0].Tag == Tag && Mappings[0].PropertyName == TEXT("IsHit"));

	// The details panel stores the variable's GUID, by which the entry follows a renamed variable.
	const FArrayProperty* MappingsProperty = CastField<FArrayProperty>(FGameplayTagBlueprintPropertyMap::StaticStruct()->FindPropertyByName(TEXT("PropertyMappings")));
	const TArray<FGameplayTagBlueprintPropertyMapping>* StoredMappings = MappingsProperty ? MappingsProperty->ContainerPtrToValuePtr<TArray<FGameplayTagBlueprintPropertyMapping>>(&ClassDefaults->TagMap) : nullptr;
	TestTrue(TEXT("The entry stores the variable's GUID"), StoredMappings && StoredMappings->Num() == 1
		&& (*StoredMappings)[0].PropertyGuid == FBlueprintEditorUtils::FindMemberVariableGuidByName(Blueprint.Get(), TEXT("IsHit")));
	FDataValidationContext ValidationContext;
	TestTrue(TEXT("The map passes its data validation"), ClassDefaults->TagMap.IsDataValid(ClassDefaults, ValidationContext) == EDataValidationResult::Valid);

	TestEqual(TEXT("As with the details panel, an object whose map matched the class defaults' gets the entry"), Subsystem->GetGameplayTagPropertyMappings(MatchingInstance.Get(), TagMap).Num(), 1);
	const TArray<FGameplayTagPropertyMappingInfo> ChangedMappings = Subsystem->GetGameplayTagPropertyMappings(ChangedInstance.Get(), TagMap);
	TestTrue(TEXT("An object whose map differs keeps its own"), ChangedMappings.Num() == 1 && ChangedMappings[0].PropertyName == TEXT("HitCount"));

	TestTrue(TEXT("Adding records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo takes the entry from the class defaults and the matching object"), Subsystem->GetGameplayTagPropertyMappings(Blueprint.Get(), TagMap).IsEmpty()
		&& Subsystem->GetGameplayTagPropertyMappings(MatchingInstance.Get(), TagMap).IsEmpty());
	TestTrue(TEXT("and to redo"), GEditor->RedoTransaction());
	TestTrue(TEXT("Redo adds it back to both"), Subsystem->GetGameplayTagPropertyMappings(Blueprint.Get(), TagMap).Num() == 1
		&& Subsystem->GetGameplayTagPropertyMappings(MatchingInstance.Get(), TagMap).Num() == 1);

	TestEqual(TEXT("The next entry is added at the end"), Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), TagMap, OtherTag, TEXT("HitFloat")), 1);
	Subsystem->RemoveGameplayTagPropertyMapping(Blueprint.Get(), TagMap, 0);
	const TArray<FGameplayTagPropertyMappingInfo> AfterRemove = Subsystem->GetGameplayTagPropertyMappings(Blueprint.Get(), TagMap);
	TestTrue(TEXT("Remove takes the entry at the index"), AfterRemove.Num() == 1 && AfterRemove[0].PropertyName == TEXT("HitFloat"));
	const TArray<FGameplayTagPropertyMappingInfo> MatchingAfterRemove = Subsystem->GetGameplayTagPropertyMappings(MatchingInstance.Get(), TagMap);
	TestTrue(TEXT("and from the matching object"), MatchingAfterRemove.Num() == 1 && MatchingAfterRemove[0].PropertyName == TEXT("HitFloat"));
	TestTrue(TEXT("Removing records a transaction to undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores the removed entry"), Subsystem->GetGameplayTagPropertyMappings(Blueprint.Get(), TagMap).Num(), 2);

	const FName DefaultsOnlyTagMap = GET_MEMBER_NAME_CHECKED(UGameplayAbilitiesEditorTestTagMapOwner, DefaultsOnlyTagMap);
	TestEqual(TEXT("A map edited in the class defaults only can be changed there"), Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), DefaultsOnlyTagMap, Tag, TEXT("HitCount")), 0);

	ExpectScriptError(*this, TEXT("AddGameplayTagPropertyMapping: 'HitDouble' is not a property the map of"), [Subsystem, &Blueprint, &TagMap, &Tag]()
	{
		Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), TagMap, Tag, TEXT("HitDouble"));
	});
	ExpectScriptError(*this, TEXT("AddGameplayTagPropertyMapping: 'NativeCount' is not a property the map of"), [Subsystem, &Blueprint, &TagMap, &Tag]()
	{
		Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), TagMap, Tag, TEXT("NativeCount"));
	});
	ExpectScriptError(*this, TEXT("already maps Tests.GenericTag, and only the first entry for a tag is updated"), [Subsystem, &Blueprint, &TagMap, &Tag]()
	{
		Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), TagMap, Tag, TEXT("HitCount"));
	});
	ExpectScriptError(*this, TEXT("AddGameplayTagPropertyMapping needs a gameplay tag, not an empty one"), [Subsystem, &Blueprint, &TagMap]()
	{
		Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), TagMap, FGameplayTag(), TEXT("IsHit"));
	});
	ExpectScriptError(*this, TEXT("GetGameplayTagPropertyMappings: GameplayAbilitiesEditorTestTagMapOwner has no Gameplay Tag Blueprint Property Map property named 'NativeCount'"), [Subsystem]()
	{
		Subsystem->GetGameplayTagPropertyMappings(UGameplayAbilitiesEditorTestTagMapOwner::StaticClass(), TEXT("NativeCount"));
	});
	ExpectScriptError(*this, TEXT("do not edit ReadOnlyTagMap"), [Subsystem, &Blueprint, &Tag]()
	{
		Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), GET_MEMBER_NAME_CHECKED(UGameplayAbilitiesEditorTestTagMapOwner, ReadOnlyTagMap), Tag, TEXT("IsHit"));
	});
	ExpectScriptError(*this, TEXT("do not edit LockedTagMap"), [Subsystem, &Blueprint, &Tag]()
	{
		Subsystem->AddGameplayTagPropertyMapping(Blueprint.Get(), GET_MEMBER_NAME_CHECKED(UGameplayAbilitiesEditorTestTagMapOwner, LockedTagMap), Tag, TEXT("IsHit"));
	});
	ExpectScriptError(*this, TEXT("do not edit DefaultsOnlyTagMap"),[Subsystem, &ChangedInstance, &DefaultsOnlyTagMap, &Tag]()
	{
		Subsystem->AddGameplayTagPropertyMapping(ChangedInstance.Get(), DefaultsOnlyTagMap, Tag, TEXT("IsHit"));
	});
	ExpectScriptError(*this, TEXT("RemoveGameplayTagPropertyMapping: Default__GameplayAbilitiesEditorTestTagMapOwner is the class defaults of the native class GameplayAbilitiesEditorTestTagMapOwner"), [Subsystem, &TagMap]()
	{
		Subsystem->RemoveGameplayTagPropertyMapping(UGameplayAbilitiesEditorTestTagMapOwner::StaticClass(), TagMap, 0);
	});
	UGameplayAbilitiesEditorTestTagMapOwner* NativeDefaultSubobject = GetDefault<UGameplayAbilitiesEditorTestTagMapOwnerHolder>()->Owner;
	ExpectScriptError(*this, TEXT("AddGameplayTagPropertyMapping: Owner is inside Default__GameplayAbilitiesEditorTestTagMapOwnerHolder, the class defaults of the native class GameplayAbilitiesEditorTestTagMapOwnerHolder"),
		[Subsystem, NativeDefaultSubobject, &TagMap, &Tag]()
	{
		Subsystem->AddGameplayTagPropertyMapping(NativeDefaultSubobject, TagMap, Tag, TEXT("IsHit"));
	});
	TestTrue(TEXT("A native class's default subobject is left as it was"), Subsystem->GetGameplayTagPropertyMappings(NativeDefaultSubobject, TagMap).IsEmpty());
	ExpectScriptError(*this, TEXT("RemoveGameplayTagPropertyMapping: Index 7 is outside the 2 entries"), [Subsystem, &Blueprint, &TagMap]()
	{
		Subsystem->RemoveGameplayTagPropertyMapping(Blueprint.Get(), TagMap, 7);
	});
	ExpectScriptError(*this, TEXT("GetGameplayTagPropertyMappingOptions needs an object, class or Blueprint that has a Gameplay Tag Blueprint Property Map; got None"), [Subsystem, &TagMap]()
	{
		Subsystem->GetGameplayTagPropertyMappingOptions(nullptr, TagMap);
	});
	TestEqual(TEXT("Refused changes leave the map as it was"), Subsystem->GetGameplayTagPropertyMappings(Blueprint.Get(), TagMap).Num(), 2);
	TestEqual(TEXT("and the object's defaults-only map with only the entry its class defaults gave it"), Subsystem->GetGameplayTagPropertyMappings(ChangedInstance.Get(), DefaultsOnlyTagMap).Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayAbilitiesEditorSubsystemCueTriggerKeysTest, "System.AbilitySystem.EditorSubsystem.GameplayCueTriggerKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGameplayAbilitiesEditorSubsystemCueTriggerKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameplayAbilitiesEditor::Tests;

	UGameplayAbilitiesEditorSubsystem* Subsystem = GetSubsystem(*this);
	if (Subsystem == nullptr)
	{
		return false;
	}
	for (const TCHAR* Name : { TEXT("GetGameplayCueTriggerKeys"), TEXT("AddGameplayCueTriggerKey"), TEXT("SetGameplayCueTriggerKeyValue"), TEXT("SetGameplayCueTriggerKeyFrame"),
		TEXT("RemoveGameplayCueTriggerKey") })
	{
		TestTrue(FString::Printf(TEXT("%s is script-only"), Name), IsPythonOnly(*UGameplayAbilitiesEditorSubsystem::StaticClass(), Name));
	}

	const FGameplayTag CueTag = UGameplayTagsManager::Get().AddNativeGameplayTag(TEXT("GameplayCue.GASEdTest.GASEdTestHero.Burst"), TEXT("Gameplay Abilities editor subsystem test"));
	// Defined by the Gameplay Abilities runtime tests; editor modules cannot define native tags.
	const FGameplayTag NonCueTag = FGameplayTag::RequestGameplayTag(TEXT("Tests.GenericTag"), false);
	if (!TestTrue(TEXT("The test tags exist"), CueTag.IsValid() && NonCueTag.IsValid()))
	{
		return false;
	}
	if (!TestFalse(TEXT("No editor transaction is open"), GEditor->Trans->IsActive()))
	{
		return false;
	}
	const FScopedUndoBuffer UndoBuffer;

	const TStrongObjectPtr<ULevelSequence> Sequence(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
	Sequence->Initialize();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	// 800 ticks a display-rate frame.
	MovieScene->SetDisplayRate(FFrameRate(30, 1));
	MovieScene->SetTickResolutionDirectly(FFrameRate(24000, 1));
	UMovieSceneGameplayCueTrack* Track = MovieScene->AddTrack<UMovieSceneGameplayCueTrack>();
	if (!TestNotNull(TEXT("A Gameplay Cue track is added"), Track))
	{
		return false;
	}
	// As MovieSceneTrackExtensions::AddSectionOfClass adds one.
	UMovieSceneGameplayCueTriggerSection* Section = NewObject<UMovieSceneGameplayCueTriggerSection>(Track, NAME_None, RF_Transactional);
	Track->AddSection(*Section);

	const auto GetFrames = [Subsystem, Section](EMovieSceneTimeUnit TimeUnit)
	{
		TArray<int32> Frames;
		for (const FGameplayCueTriggerKeyInfo& Key : Subsystem->GetGameplayCueTriggerKeys(Section, TimeUnit))
		{
			Frames.Add(Key.Frame.Value);
		}
		return Frames;
	};
	// Returns no tag for a missing key, which the frame checks before each use rule out.
	const auto GetKeyCue = [Subsystem, Section](int32 Index)
	{
		const TArray<FGameplayCueTriggerKeyInfo> CurrentKeys = Subsystem->GetGameplayCueTriggerKeys(Section);
		return CurrentKeys.IsValidIndex(Index) ? CurrentKeys[Index].Value.Cue.GameplayCueTag : FGameplayTag();
	};

	TestTrue(TEXT("A new trigger section has no keys"), Subsystem->GetGameplayCueTriggerKeys(Section).IsEmpty());

	FMovieSceneGameplayCueKey Burst;
	Burst.Cue.GameplayCueTag = CueTag;
	Burst.NormalizedMagnitude = 0.5f;
	TestEqual(TEXT("The first key is at index 0"), Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(10), Burst), 0);
	TestEqual(TEXT("A key with no cue yet can be added, and is ordered by its frame"), Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(5), FMovieSceneGameplayCueKey()), 0);
	const TArray<FGameplayCueTriggerKeyInfo> Keys = Subsystem->GetGameplayCueTriggerKeys(Section);
	TestTrue(TEXT("The keys read back in display-rate frames, with their cues"), Keys.Num() == 2
		&& Keys[0].Frame == FFrameNumber(5) && !Keys[0].Value.Cue.GameplayCueTag.IsValid()
		&& Keys[1].Frame == FFrameNumber(10) && Keys[1].Value.Cue.GameplayCueTag == CueTag && Keys[1].Value.NormalizedMagnitude == 0.5f);
	TestTrue(TEXT("and in tick resolution"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8000 }));

	TestTrue(TEXT("Adding records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo takes the key away"), GetFrames(EMovieSceneTimeUnit::DisplayRate) == TArray<int32>({ 10 }));
	TestTrue(TEXT("and to redo"), GEditor->RedoTransaction());
	TestTrue(TEXT("Redo adds it back"), GetFrames(EMovieSceneTimeUnit::DisplayRate) == TArray<int32>({ 5, 10 }));

	TestEqual(TEXT("A key moved past another gets its new index"), Subsystem->SetGameplayCueTriggerKeyFrame(Section, 0, FFrameNumber(20)), 1);
	const TArray<FGameplayCueTriggerKeyInfo> MovedKeys = Subsystem->GetGameplayCueTriggerKeys(Section);
	TestTrue(TEXT("and its frame, keeping its cue"), MovedKeys.Num() == 2 && MovedKeys[1].Frame == FFrameNumber(20) && !MovedKeys[1].Value.Cue.GameplayCueTag.IsValid());
	TestTrue(TEXT("Moving records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo puts the key back"), GetFrames(EMovieSceneTimeUnit::DisplayRate) == TArray<int32>({ 5, 10 }));

	Subsystem->SetGameplayCueTriggerKeyValue(Section, 0, Burst);
	const TArray<FGameplayCueTriggerKeyInfo> SetKeys = Subsystem->GetGameplayCueTriggerKeys(Section);
	TestTrue(TEXT("Setting a key's cue leaves it at its frame"), SetKeys.Num() == 2 && SetKeys[0].Frame == FFrameNumber(5) && SetKeys[0].Value.Cue.GameplayCueTag == CueTag);
	TestTrue(TEXT("Setting records a transaction to undo"), GEditor->UndoTransaction());
	TestFalse(TEXT("Undo takes the cue back"), GetKeyCue(0).IsValid());

	// A key between two display-rate frames, as dragging it without snapping leaves it.
	TestEqual(TEXT("A key can be added in tick resolution"), Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(8400), Burst, EMovieSceneTimeUnit::TickResolution), 2);
	TestTrue(TEXT("It reads as the display-rate frame before it"), GetFrames(EMovieSceneTimeUnit::DisplayRate) == TArray<int32>({ 5, 10, 10 }));
	TestTrue(TEXT("and exactly in tick resolution"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8000, 8400 }));
	Subsystem->SetGameplayCueTriggerKeyValue(Section, 2, FMovieSceneGameplayCueKey());
	TestTrue(TEXT("Setting its cue leaves it between the frames"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8000, 8400 }));
	TestTrue(TEXT("Undoing the cue change"), GEditor->UndoTransaction());

	TestEqual(TEXT("As in Sequencer, keying a frame that has a key sets that key"), Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(10), FMovieSceneGameplayCueKey()), 1);
	TestTrue(TEXT("rather than adding another"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8000, 8400 }));
	TestFalse(TEXT("and the key has the new cue"), GetKeyCue(1).IsValid());
	TestTrue(TEXT("Keying it records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo gives the key its cue back"), GetKeyCue(1) == CueTag);

	TestEqual(TEXT("A key moved onto a frame that has a key returns its index"), Subsystem->SetGameplayCueTriggerKeyFrame(Section, 0, FFrameNumber(10)), 0);
	TestTrue(TEXT("and, as dropping a dragged key in Sequencer does, replaces the key there"),
		GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 8000, 8400 }));
	TestFalse(TEXT("The key left there is the moved one, with its own cue"), GetKeyCue(0).IsValid());
	TestTrue(TEXT("Undoing the move"), GEditor->UndoTransaction());
	TestTrue(TEXT("restores the replaced key"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8000, 8400 }) && GetKeyCue(1) == CueTag);

	Subsystem->RemoveGameplayCueTriggerKey(Section, 1);
	TestTrue(TEXT("Remove takes the key at the index"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8400 }));
	TestTrue(TEXT("Removing records a transaction to undo"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the removed key"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8000, 8400 }));

	Section->SetRange(TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(24000)));
	Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(60), Burst);
	TestTrue(TEXT("As keying in Sequencer does, a bounded section grows to include a key's frame"), Section->GetRange().Contains(FFrameNumber(48000)));
	Subsystem->RemoveGameplayCueTriggerKey(Section, 3);

	ExpectScriptError(*this, TEXT("GetGameplayCueTriggerKeys needs a Gameplay Cue trigger section, not None"), [Subsystem]()
	{
		Subsystem->GetGameplayCueTriggerKeys(nullptr);
	});
	UMovieSceneGameplayCueTriggerSection* LooseSection = NewObject<UMovieSceneGameplayCueTriggerSection>(MovieScene);
	ExpectScriptError(*this, FString::Printf(TEXT("%s is not on a track of a sequence"), *LooseSection->GetPathName()), [Subsystem, LooseSection]()
	{
		Subsystem->AddGameplayCueTriggerKey(LooseSection, FFrameNumber(1), FMovieSceneGameplayCueKey());
	});
	// A section removed from its track still has the track as its outer.
	UMovieSceneGameplayCueTriggerSection* RemovedSection = NewObject<UMovieSceneGameplayCueTriggerSection>(Track, NAME_None, RF_Transactional);
	Track->AddSection(*RemovedSection);
	Track->RemoveSection(*RemovedSection);
	ExpectScriptError(*this, FString::Printf(TEXT("%s is not on a track of a sequence"), *RemovedSection->GetPathName()), [Subsystem, RemovedSection]()
	{
		Subsystem->GetGameplayCueTriggerKeys(RemovedSection);
	});
	FMovieSceneGameplayCueKey NonCue;
	NonCue.Cue.GameplayCueTag = NonCueTag;
	ExpectScriptError(*this, TEXT("AddGameplayCueTriggerKey: 'Tests.GenericTag' is not a gameplay cue tag (one under GameplayCue)"), [Subsystem, Section, &NonCue]()
	{
		Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(1), NonCue);
	});
	ExpectScriptError(*this, TEXT("SetGameplayCueTriggerKeyValue: 'Tests.GenericTag' is not a gameplay cue tag"), [Subsystem, Section, &NonCue]()
	{
		Subsystem->SetGameplayCueTriggerKeyValue(Section, 0, NonCue);
	});
	FMovieSceneGameplayCueKey TooStrong = Burst;
	TooStrong.NormalizedMagnitude = 2.0f;
	ExpectScriptError(*this, TEXT("AddGameplayCueTriggerKey: NormalizedMagnitude 2.000000 is outside 0 to 1"), [Subsystem, Section, &TooStrong]()
	{
		Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(1), TooStrong);
	});
	ExpectScriptError(*this, TEXT("SetGameplayCueTriggerKeyFrame: Index 9 is outside the 3 keys of"), [Subsystem, Section]()
	{
		Subsystem->SetGameplayCueTriggerKeyFrame(Section, 9, FFrameNumber(1));
	});
	ExpectScriptError(*this, TEXT("SetGameplayCueTriggerKeyValue: Index 3 is outside the 3 keys of"), [Subsystem, Section, &Burst]()
	{
		Subsystem->SetGameplayCueTriggerKeyValue(Section, 3, Burst);
	});
	ExpectScriptError(*this, TEXT("RemoveGameplayCueTriggerKey: Index -1 is outside the 3 keys of"), [Subsystem, Section]()
	{
		Subsystem->RemoveGameplayCueTriggerKey(Section, -1);
	});
	// At 30 fps over 24000 ticks these are 2.4 billion ticks from 0, which a frame number cannot hold.
	const TRange<FFrameNumber> BoundedRange = Section->GetRange();
	ExpectScriptError(*this, TEXT("AddGameplayCueTriggerKey: Frame 3000000 is out of range for the tick resolution of the sequence of"), [Subsystem, Section, &Burst]()
	{
		Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(3000000), Burst);
	});
	ExpectScriptError(*this, TEXT("SetGameplayCueTriggerKeyFrame: Frame -3000000 is out of range for the tick resolution of the sequence of"), [Subsystem, Section]()
	{
		Subsystem->SetGameplayCueTriggerKeyFrame(Section, 0, FFrameNumber(-3000000));
	});
	TestTrue(TEXT("A refused frame does not grow the section"), Section->GetRange() == BoundedRange);

	const auto ReadOnlyError = [Section](const TCHAR* FunctionName)
	{
		return FString::Printf(TEXT("%s: %s is locked, or its sequence is read-only"), FunctionName, *Section->GetPathName());
	};
	Section->SetIsLocked(true);
	ExpectScriptError(*this, ReadOnlyError(TEXT("AddGameplayCueTriggerKey")), [Subsystem, Section, &Burst]()
	{
		Subsystem->AddGameplayCueTriggerKey(Section, FFrameNumber(1), Burst);
	});
	ExpectScriptError(*this, ReadOnlyError(TEXT("RemoveGameplayCueTriggerKey")), [Subsystem, Section]()
	{
		Subsystem->RemoveGameplayCueTriggerKey(Section, 0);
	});
	TestEqual(TEXT("A locked section's keys can still be read"), Subsystem->GetGameplayCueTriggerKeys(Section).Num(), 3);
	Section->SetIsLocked(false);
	MovieScene->SetReadOnly(true);
	ExpectScriptError(*this, ReadOnlyError(TEXT("SetGameplayCueTriggerKeyFrame")), [Subsystem, Section]()
	{
		Subsystem->SetGameplayCueTriggerKeyFrame(Section, 0, FFrameNumber(1));
	});
	ExpectScriptError(*this, ReadOnlyError(TEXT("SetGameplayCueTriggerKeyValue")), [Subsystem, Section, &Burst]()
	{
		Subsystem->SetGameplayCueTriggerKeyValue(Section, 0, Burst);
	});
	MovieScene->SetReadOnly(false);

	TestTrue(TEXT("Refused changes leave the keys as they were"), GetFrames(EMovieSceneTimeUnit::TickResolution) == TArray<int32>({ 4000, 8000, 8400 }));

	// Keys written on display-rate frames read back on them when a frame is not a whole number of ticks: at 29.97 fps a frame is 800.8 ticks,
	// so frame 3 is rounded to tick 2402, just before it; and at 30 fps over a tick resolution of 10, a tick is three frames.
	struct FRateCase
	{
		const TCHAR* Description;
		FFrameRate DisplayRate;
		FFrameRate TickResolution;
		TArray<int32> Frames;
	};
	const FRateCase RateCases[] =
	{
		{ TEXT("29.97 fps over 24000 ticks"), FFrameRate(30000, 1001), FFrameRate(24000, 1), { 1, 2, 3 } },
		{ TEXT("30 fps over 10 ticks"), FFrameRate(30, 1), FFrameRate(10, 1), { 3, 6 } },
	};
	for (const FRateCase& RateCase : RateCases)
	{
		const TStrongObjectPtr<ULevelSequence> RateSequence(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
		RateSequence->Initialize();
		RateSequence->GetMovieScene()->SetDisplayRate(RateCase.DisplayRate);
		RateSequence->GetMovieScene()->SetTickResolutionDirectly(RateCase.TickResolution);
		UMovieSceneGameplayCueTrack* RateTrack = RateSequence->GetMovieScene()->AddTrack<UMovieSceneGameplayCueTrack>();
		if (!TestNotNull(TEXT("A Gameplay Cue track is added to the sequence"), RateTrack))
		{
			return false;
		}
		UMovieSceneGameplayCueTriggerSection* RateSection = NewObject<UMovieSceneGameplayCueTriggerSection>(RateTrack, NAME_None, RF_Transactional);
		RateTrack->AddSection(*RateSection);
		for (const int32 Frame : RateCase.Frames)
		{
			Subsystem->AddGameplayCueTriggerKey(RateSection, FFrameNumber(Frame), Burst);
		}
		TArray<int32> ReadFrames;
		for (const FGameplayCueTriggerKeyInfo& Key : Subsystem->GetGameplayCueTriggerKeys(RateSection))
		{
			ReadFrames.Add(Key.Frame.Value);
		}
		TestTrue(FString::Printf(TEXT("Keys written on frames at %s read back on them"), RateCase.Description), ReadFrames == RateCase.Frames);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
