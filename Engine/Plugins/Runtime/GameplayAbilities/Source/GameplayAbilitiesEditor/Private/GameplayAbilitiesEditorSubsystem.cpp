// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayAbilitiesEditorSubsystem.h"

#include "AbilitySystemGlobals.h"
#include "Engine/Blueprint.h"
#include "GameplayCueManager.h"
#include "GameplayCueSet.h"
#include "GameplayCueTranslator.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponent.h"
#include "GameplayEffectExecutionCalculation.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FrameRate.h"
#include "MovieScene.h"
#include "MovieSceneTrack.h"
#include "ScopedTransaction.h"
#include "Sequencer/MovieSceneGameplayCueSections.h"
#include "Templates/Function.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbilitiesEditorSubsystem)

#define LOCTEXT_NAMESPACE "GameplayAbilitiesEditorSubsystem"

namespace UE::GameplayAbilitiesEditor::Private
{
	void RaiseScriptError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		else
		{
			FFrame::KismetExecutionMessage(*Message, ELogVerbosity::Error);
		}
	}

	/** A Blueprint or class stands for its class default object, which is what the Blueprint editor's details edit. */
	UObject* ResolveClassDefaults(UObject* Object)
	{
		if (const UBlueprint* Blueprint = Cast<UBlueprint>(Object))
		{
			return Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
		}
		if (const UClass* Class = Cast<UClass>(Object))
		{
			return Class->GetDefaultObject();
		}
		return Object;
	}

	UGameplayEffect* ResolveGameplayEffect(UObject* GameplayEffect, const TCHAR* FunctionName)
	{
		UGameplayEffect* Effect = Cast<UGameplayEffect>(ResolveClassDefaults(GameplayEffect));
		if (Effect == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s needs a Gameplay Effect (a Gameplay Effect Blueprint, its class or a Gameplay Effect object); got %s"),
				FunctionName, *GetNameSafe(GameplayEffect)));
		}
		return Effect;
	}

	/**
	 * Resolves a Gameplay Effect to change. A native class default object is refused: it is never saved, yet a component added to it is copied
	 * into every Gameplay Effect Blueprint deriving from it that compiles (UGameplayEffect::PostCDOCompiledFixupSubobjects), and a change to its
	 * executions reaches loaded Gameplay Effects inheriting them, which do save it.
	 */
	UGameplayEffect* ResolveGameplayEffectToEdit(UObject* GameplayEffect, const TCHAR* FunctionName)
	{
		UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, FunctionName);
		if (Effect && Effect->HasAnyFlags(RF_ClassDefaultObject) && Effect->GetClass()->HasAnyClassFlags(CLASS_Native))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s is the class defaults of the native class %s, which Gameplay Effect Blueprints deriving from it inherit; edit a Gameplay Effect Blueprint instead"),
				FunctionName, *Effect->GetName(), *Effect->GetClass()->GetName()));
			return nullptr;
		}
		return Effect;
	}

	/** GEComponents is protected; the details panel edits it through reflection too. */
	FArrayProperty* FindComponentsProperty()
	{
		return CastField<FArrayProperty>(UGameplayEffect::StaticClass()->FindPropertyByName(TEXT("GEComponents")));
	}

	TArray<TObjectPtr<UGameplayEffectComponent>>* GetComponents(UGameplayEffect& Effect, const TCHAR* FunctionName)
	{
		const FArrayProperty* ComponentsProperty = FindComponentsProperty();
		if (!ensureMsgf(ComponentsProperty, TEXT("UGameplayEffect::GEComponents not found")))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: UGameplayEffect has no GEComponents property"), FunctionName));
			return nullptr;
		}
		return ComponentsProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UGameplayEffectComponent>>>(&Effect);
	}

	bool ListsComponent(const UGameplayEffect& Effect, const UGameplayEffectComponent* Component)
	{
		const FArrayProperty* ComponentsProperty = FindComponentsProperty();
		return ComponentsProperty && ComponentsProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UGameplayEffectComponent>>>(&Effect)->Contains(Component);
	}

	/**
	 * The loaded objects based on an archetype whose value of Property still matches the archetype's: the objects the details panel
	 * also changes when it edits that property on the archetype (FPropertyNode::GatherInstancesAffectedByContainerPropertyChange).
	 * Gather them before changing the archetype.
	 */
	template <typename ObjectType>
	TArray<ObjectType*> GatherInstancesWithSameValue(ObjectType& Archetype, const FProperty& Property)
	{
		TArray<ObjectType*> Matching;
		if (!Archetype.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			return Matching;
		}

		TArray<UObject*> Instances;
		Archetype.GetArchetypeInstances(Instances);
		const void* ArchetypeValue = Property.ContainerPtrToValuePtr<void>(&Archetype);
		for (UObject* Instance : Instances)
		{
			ObjectType* TypedInstance = Cast<ObjectType>(Instance);
			if (TypedInstance
				&& !TypedInstance->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists)
				&& TypedInstance->IsBasedOnArchetype(&Archetype)
				&& Property.Identical(ArchetypeValue, Property.ContainerPtrToValuePtr<void>(TypedInstance), PPF_DeepComparison))
			{
				Matching.Add(TypedInstance);
			}
		}
		return Matching;
	}

	FProperty* FindExecutionsProperty()
	{
		return UGameplayEffect::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UGameplayEffect, Executions));
	}

	/**
	 * Brackets an edit of one property of an object as an undoable change, with PreEditChange and PostEditChangeProperty. The change is
	 * reported as a ValueSet of Property itself, also when an entry of an array inside it is added or removed (which the details panel
	 * reports as an ArrayAdd or ArrayRemove of the inner array). OnChanged runs after PostEditChangeProperty, inside the transaction.
	 */
	struct FScopedPropertyEdit
	{
		FScopedPropertyEdit(UObject& InObject, FProperty* InProperty, const FText& Description, TFunction<void()> InOnChanged = nullptr)
			: Transaction(Description)
			, Object(InObject)
			, Property(InProperty)
			, OnChanged(MoveTemp(InOnChanged))
		{
			// As the details panel does: a Blueprint's class default object is not transactional until it is first edited.
			Object.SetFlags(RF_Transactional);
			Object.Modify();
			Object.PreEditChange(Property);
		}

		~FScopedPropertyEdit()
		{
			FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
			Object.PostEditChangeProperty(ChangedEvent);
			if (OnChanged)
			{
				OnChanged();
			}
		}

		FScopedTransaction Transaction;
		UObject& Object;
		FProperty* Property;
		TFunction<void()> OnChanged;
	};

	/** Brackets an edit of one Gameplay Effect property (see FScopedPropertyEdit). */
	struct FScopedGameplayEffectEdit : public FScopedPropertyEdit
	{
		FScopedGameplayEffectEdit(UGameplayEffect& Effect, FProperty* InProperty, const FText& Description)
			// PostEditChangeProperty does not refresh the tags cached from the components.
			: FScopedPropertyEdit(Effect, InProperty, Description, [&Effect]() { Effect.OnGameplayEffectChanged(); })
		{
		}
	};

	const UGameplayEffectExecutionCalculation* GetExecutionCalculation(const UGameplayEffect& Effect, int32 ExecutionIndex, const TCHAR* FunctionName)
	{
		if (!Effect.Executions.IsValidIndex(ExecutionIndex))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: ExecutionIndex %d is outside the %d executions of %s"),
				FunctionName, ExecutionIndex, Effect.Executions.Num(), *Effect.GetName()));
			return nullptr;
		}
		const TSubclassOf<UGameplayEffectExecutionCalculation> CalculationClass = Effect.Executions[ExecutionIndex].CalculationClass;
		if (!CalculationClass)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: execution %d of %s has no Calculation Class"), FunctionName, ExecutionIndex, *Effect.GetName()));
			return nullptr;
		}
		return CalculationClass->GetDefaultObject<UGameplayEffectExecutionCalculation>();
	}

	bool IsValidScopedModifier(const UGameplayEffect& Effect, int32 ExecutionIndex, int32 ModifierIndex, const TCHAR* FunctionName)
	{
		const TArray<FGameplayEffectExecutionScopedModifierInfo>& Modifiers = Effect.Executions[ExecutionIndex].CalculationModifiers;
		if (!Modifiers.IsValidIndex(ModifierIndex))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: ModifierIndex %d is outside the %d scoped modifiers of execution %d"),
				FunctionName, ModifierIndex, Modifiers.Num(), ExecutionIndex));
			return false;
		}
		return true;
	}

	/**
	 * Sets the scoped modifier's backing data, undoably, unless it already has it. On a class default object or other archetype, the loaded
	 * Gameplay Effects whose Executions still match the archetype's get the change too, each recorded in the same transaction.
	 */
	void SetScopedModifierBackingData(UGameplayEffect& Effect, int32 ExecutionIndex, int32 ModifierIndex, const FText& Description,
		TFunctionRef<void(FGameplayEffectExecutionScopedModifierInfo&)> SetBackingData)
	{
		const FGameplayEffectExecutionScopedModifierInfo& CurrentModifier = Effect.Executions[ExecutionIndex].CalculationModifiers[ModifierIndex];
		FGameplayEffectExecutionScopedModifierInfo NewModifier = CurrentModifier;
		SetBackingData(NewModifier);
		if (FGameplayEffectExecutionScopedModifierInfo::StaticStruct()->CompareScriptStruct(&CurrentModifier, &NewModifier, PPF_None))
		{
			return;
		}

		FProperty* ExecutionsProperty = FindExecutionsProperty();
		const FScopedTransaction Transaction(Description);
		// Matching Executions have the same executions and scoped modifiers, so the indices are valid for every instance.
		for (UGameplayEffect* Instance : GatherInstancesWithSameValue(Effect, *ExecutionsProperty))
		{
			FScopedGameplayEffectEdit InstanceEdit(*Instance, ExecutionsProperty, Description);
			Instance->Executions[ExecutionIndex].CalculationModifiers[ModifierIndex] = NewModifier;
		}

		FScopedGameplayEffectEdit Edit(Effect, ExecutionsProperty, Description);
		Effect.Executions[ExecutionIndex].CalculationModifiers[ModifierIndex] = NewModifier;
	}

	/** Lists the translations of ParentTagName, each followed by its own, as SGameplayCueEditor's AddChildTranslatedTags_r builds its tree. */
	void AddTranslations_r(FGameplayCueTranslationManager& TranslationManager, FName ParentTagName, const TMap<int32, UClass*>& TranslatorByRuleID,
		TArray<FName>& TagPath, TArray<FGameplayCueTranslationInfo>& OutTranslations)
	{
		TArray<FGameplayCueTranslationEditorInfo> Children;
		TranslationManager.GetTranslatedTags(ParentTagName, Children);
		for (const FGameplayCueTranslationEditorInfo& Child : Children)
		{
			FGameplayCueTranslationInfo& Translation = OutTranslations.AddDefaulted_GetRef();
			Translation.TranslatedTagName = Child.GameplayTagName;
			Translation.ParentTagName = ParentTagName;
			Translation.bTagExists = Child.GameplayTag.IsValid();
			Translation.TranslatorClass = TranslatorByRuleID.FindRef(Child.EditorData.UniqueID);
			Translation.Description = Child.EditorData.EditorDescription.IsNone() ? FString() : Child.EditorData.EditorDescription.ToString();
			Translation.ToolTip = Child.EditorData.ToolTip;

			// The editor does not guard against a cycle of rules, which would recurse forever.
			if (!TagPath.Contains(Child.GameplayTagName))
			{
				TagPath.Push(Child.GameplayTagName);
				AddTranslations_r(TranslationManager, Child.GameplayTagName, TranslatorByRuleID, TagPath, OutTranslations);
				TagPath.Pop();
			}
		}
	}

	bool IsGameplayTagPropertyMap(const FStructProperty& Property)
	{
		return Property.Struct && Property.Struct->IsChildOf(FGameplayTagBlueprintPropertyMap::StaticStruct());
	}

	/** Resolves the owner of a Gameplay Tag Blueprint Property Map and finds the map property on its class. */
	UObject* ResolvePropertyMapOwner(UObject* Owner, FName MapPropertyName, const TCHAR* FunctionName, FStructProperty*& OutMapProperty)
	{
		OutMapProperty = nullptr;
		UObject* Resolved = ResolveClassDefaults(Owner);
		if (Resolved == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s needs an object, class or Blueprint that has a Gameplay Tag Blueprint Property Map; got %s"),
				FunctionName, *GetNameSafe(Owner)));
			return nullptr;
		}

		FStructProperty* MapProperty = CastField<FStructProperty>(Resolved->GetClass()->FindPropertyByName(MapPropertyName));
		if (MapProperty == nullptr || !IsGameplayTagPropertyMap(*MapProperty))
		{
			TArray<FString> MapNames;
			for (TFieldIterator<FStructProperty> It(Resolved->GetClass()); It; ++It)
			{
				if (IsGameplayTagPropertyMap(**It))
				{
					MapNames.Add(It->GetName());
				}
			}
			RaiseScriptError(FString::Printf(TEXT("%s: %s has no Gameplay Tag Blueprint Property Map property named '%s' (its maps: %s)"),
				FunctionName, *Resolved->GetClass()->GetName(), *MapPropertyName.ToString(), MapNames.IsEmpty() ? TEXT("none") : *FString::Join(MapNames, TEXT(", "))));
			return nullptr;
		}

		OutMapProperty = MapProperty;
		return Resolved;
	}

	/**
	 * Resolves the owner of a Gameplay Tag Blueprint Property Map to change, whose details must edit the map. A native class default object
	 * is refused, as for Gameplay Effects, and so is an object inside one (such as a default subobject): it is never saved, yet Blueprints
	 * deriving from the class inherit its map.
	 */
	UObject* ResolvePropertyMapOwnerToEdit(UObject* Owner, FName MapPropertyName, const TCHAR* FunctionName, FStructProperty*& OutMapProperty)
	{
		UObject* Resolved = ResolvePropertyMapOwner(Owner, MapPropertyName, FunctionName, OutMapProperty);
		if (Resolved == nullptr)
		{
			return nullptr;
		}
		for (const UObject* Object = Resolved; Object; Object = Object->GetOuter())
		{
			if (Object->HasAnyFlags(RF_ClassDefaultObject) && Object->GetClass()->HasAnyClassFlags(CLASS_Native))
			{
				const FString Relation = (Object == Resolved) ? TEXT("is") : FString::Printf(TEXT("is inside %s,"), *Object->GetName());
				RaiseScriptError(FString::Printf(TEXT("%s: %s %s the class defaults of the native class %s, which Blueprints deriving from it inherit; edit a Blueprint instead"),
					FunctionName, *Resolved->GetName(), *Relation, *Object->GetClass()->GetName()));
				OutMapProperty = nullptr;
				return nullptr;
			}
		}
		const EPropertyFlags NotEditableHere = Resolved->IsTemplate() ? CPF_DisableEditOnTemplate : CPF_DisableEditOnInstance;
		// CanEditChange is what greys a property out in the details panel.
		if (!OutMapProperty->HasAnyPropertyFlags(CPF_Edit) || OutMapProperty->HasAnyPropertyFlags(CPF_EditConst | NotEditableHere)
			|| !Resolved->CanEditChange(OutMapProperty))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: the details of %s do not edit %s"), FunctionName, *Resolved->GetName(), *MapPropertyName.ToString()));
			OutMapProperty = nullptr;
			return nullptr;
		}
		return Resolved;
	}

	/** PropertyMappings is protected; the details panel edits it through reflection too. */
	TArray<FGameplayTagBlueprintPropertyMapping>* GetPropertyMappings(UObject& Owner, const FStructProperty& MapProperty, const TCHAR* FunctionName)
	{
		const FArrayProperty* MappingsProperty = CastField<FArrayProperty>(FGameplayTagBlueprintPropertyMap::StaticStruct()->FindPropertyByName(TEXT("PropertyMappings")));
		if (!ensureMsgf(MappingsProperty, TEXT("FGameplayTagBlueprintPropertyMap::PropertyMappings not found")))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: GameplayTagBlueprintPropertyMap has no PropertyMappings property"), FunctionName));
			return nullptr;
		}
		return MappingsProperty->ContainerPtrToValuePtr<TArray<FGameplayTagBlueprintPropertyMapping>>(MapProperty.ContainerPtrToValuePtr<void>(&Owner));
	}

	/**
	 * The properties an entry of a property map owned by an object of OwnerClass can update, as FGameplayTagBlueprintPropertyMappingDetails
	 * offers them; keep in step with its CustomizeHeader and GetPropertyGuid.
	 */
	TArray<const FProperty*> GetMappableProperties(const UClass& OwnerClass)
	{
		TArray<const FProperty*> Properties;
		for (TFieldIterator<FProperty> It(&OwnerClass); It; ++It)
		{
			const FProperty* Property = *It;
			// The map's runtime binding supports these types only, and an entry follows a renamed property by its Blueprint variable's GUID.
			FGuid Guid;
			if ((Property->IsA<FBoolProperty>() || Property->IsA<FIntProperty>() || Property->IsA<FFloatProperty>())
				&& UBlueprint::GetBlueprintFromClass(Property->GetOwnerClass())
				&& UBlueprint::GetGuidFromClassByFieldName<FProperty>(Property->GetOwnerClass(), Property->GetFName(), Guid)
				&& Guid.IsValid())
			{
				Properties.AddUnique(Property);
			}
		}
		Properties.StableSort([](const FProperty& A, const FProperty& B) { return A.GetName() < B.GetName(); });
		return Properties;
	}

	/**
	 * Changes the property map's entries, undoably. On a class default object or other archetype, the loaded objects whose map still matches
	 * the archetype's get the change too, each recorded in the same transaction.
	 */
	void EditPropertyMappings(UObject& Owner, FStructProperty& MapProperty, const FText& Description, const TCHAR* FunctionName,
		TFunctionRef<void(TArray<FGameplayTagBlueprintPropertyMapping>&)> Edit)
	{
		const FScopedTransaction Transaction(Description);
		for (UObject* Instance : GatherInstancesWithSameValue(Owner, MapProperty))
		{
			if (TArray<FGameplayTagBlueprintPropertyMapping>* InstanceMappings = GetPropertyMappings(*Instance, MapProperty, FunctionName))
			{
				FScopedPropertyEdit InstanceEdit(*Instance, &MapProperty, Description);
				Edit(*InstanceMappings);
			}
		}

		if (TArray<FGameplayTagBlueprintPropertyMapping>* Mappings = GetPropertyMappings(Owner, MapProperty, FunctionName))
		{
			FScopedPropertyEdit OwnerEdit(Owner, &MapProperty, Description);
			Edit(*Mappings);
		}
	}

	/** The channel of a Gameplay Cue trigger section, and the movie scene whose frame rates convert its key times. */
	FMovieSceneGameplayCueChannel* GetTriggerChannel(UMovieSceneGameplayCueTriggerSection* Section, const TCHAR* FunctionName, const UMovieScene*& OutMovieScene)
	{
		OutMovieScene = nullptr;
		if (Section == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s needs a Gameplay Cue trigger section, not None"), FunctionName));
			return nullptr;
		}
		// UMovieSceneSection::ExpandToFrame checks for the track. A section removed from its track keeps the track as its outer.
		const UMovieScene* MovieScene = Section->GetTypedOuter<UMovieScene>();
		const UMovieSceneTrack* Track = Section->GetTypedOuter<UMovieSceneTrack>();
		if (MovieScene == nullptr || Track == nullptr || !Track->HasSection(*Section))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s is not on a track of a sequence"), FunctionName, *Section->GetPathName()));
			return nullptr;
		}
		FMovieSceneGameplayCueChannel* Channel = Section->GetChannelProxy().GetChannel<FMovieSceneGameplayCueChannel>(0);
		if (!ensureMsgf(Channel, TEXT("Gameplay Cue trigger section %s has no gameplay cue channel"), *Section->GetPathName()))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s has no gameplay cue channel"), FunctionName, *Section->GetPathName()));
			return nullptr;
		}
		OutMovieScene = MovieScene;
		return Channel;
	}

	/** The channel of a Gameplay Cue trigger section to change; Sequencer does not key a locked section, or any in a read-only sequence. */
	FMovieSceneGameplayCueChannel* GetTriggerChannelToEdit(UMovieSceneGameplayCueTriggerSection* Section, const TCHAR* FunctionName, const UMovieScene*& OutMovieScene)
	{
		FMovieSceneGameplayCueChannel* Channel = GetTriggerChannel(Section, FunctionName, OutMovieScene);
		if (Channel && Section && Section->IsReadOnly())
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s is locked, or its sequence is read-only"), FunctionName, *Section->GetPathName()));
			OutMovieScene = nullptr;
			return nullptr;
		}
		return Channel;
	}

	bool IsValidTriggerKeyIndex(const FMovieSceneGameplayCueChannel& Channel, int32 Index, const UMovieSceneGameplayCueTriggerSection& Section, const TCHAR* FunctionName)
	{
		const int32 NumKeys = Channel.GetData().GetTimes().Num();
		if (Index < 0 || Index >= NumKeys)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: Index %d is outside the %d keys of %s"), FunctionName, Index, NumKeys, *Section.GetPathName()));
			return false;
		}
		return true;
	}

	/** Checks the parts of a key value its details constrain: a gameplay cue tag, or none yet, and a magnitude within its clamp. */
	bool IsValidTriggerKeyValue(const FMovieSceneGameplayCueKey& Value, const TCHAR* FunctionName)
	{
		const FGameplayTag& CueTag = Value.Cue.GameplayCueTag;
		if (CueTag.IsValid() && !CueTag.MatchesTag(UGameplayCueSet::BaseGameplayCueTag()))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: '%s' is not a gameplay cue tag (one under %s)"),
				FunctionName, *CueTag.ToString(), *UGameplayCueSet::BaseGameplayCueTag().ToString()));
			return false;
		}
		if (!(Value.NormalizedMagnitude >= 0.0f && Value.NormalizedMagnitude <= 1.0f))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: NormalizedMagnitude %f is outside 0 to 1"), FunctionName, Value.NormalizedMagnitude));
			return false;
		}
		return true;
	}

	FFrameNumber TriggerFrameToTicks(const UMovieScene& MovieScene, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit)
	{
		return TimeUnit == EMovieSceneTimeUnit::DisplayRate
			? FFrameRate::TransformTime(FFrameTime(Frame), MovieScene.GetDisplayRate(), MovieScene.GetTickResolution()).RoundToFrame()
			: Frame;
	}

	/**
	 * Converts a frame a script gives to ticks. The conversion clamps a display-rate frame whose ticks do not fit in a frame number, so this
	 * refuses one past half the range, as Sequencer scripting does. A frame given in tick resolution is used as it is, as there.
	 */
	bool TryTriggerFrameToTicks(const UMovieScene& MovieScene, FFrameNumber Frame, EMovieSceneTimeUnit TimeUnit, const UMovieSceneGameplayCueTriggerSection& Section,
		const TCHAR* FunctionName, FFrameNumber& OutTicks)
	{
		if (TimeUnit == EMovieSceneTimeUnit::DisplayRate)
		{
			const double Ticks = static_cast<double>(Frame.Value) * MovieScene.GetTickResolution().AsDecimal() / MovieScene.GetDisplayRate().AsDecimal();
			if (!(FMath::Abs(Ticks) <= static_cast<double>(MAX_int32) / 2.0))
			{
				RaiseScriptError(FString::Printf(TEXT("%s: Frame %d is out of range for the tick resolution of the sequence of %s"),
					FunctionName, Frame.Value, *Section.GetPathName()));
				return false;
			}
		}
		OutTicks = TriggerFrameToTicks(MovieScene, Frame, TimeUnit);
		return true;
	}

	/**
	 * Keys between display-rate frames read as the frame before them. A key written on a frame is rounded to the nearest tick, which can fall just
	 * before the frame when a frame is not a whole number of ticks (as at 29.97 fps), so a key where writing a frame puts it reads as that frame.
	 */
	FFrameNumber TriggerTicksToFrame(const UMovieScene& MovieScene, FFrameNumber Ticks, EMovieSceneTimeUnit TimeUnit)
	{
		if (TimeUnit != EMovieSceneTimeUnit::DisplayRate)
		{
			return Ticks;
		}
		const FFrameTime DisplayTime = FFrameRate::TransformTime(FFrameTime(Ticks), MovieScene.GetTickResolution(), MovieScene.GetDisplayRate());
		const FFrameNumber NearestFrame = DisplayTime.RoundToFrame();
		return TriggerFrameToTicks(MovieScene, NearestFrame, EMovieSceneTimeUnit::DisplayRate) == Ticks ? NearestFrame : DisplayTime.FloorToFrame();
	}
}

FGameplayAttribute UGameplayAbilitiesEditorSubsystem::MakeGameplayAttribute(TSubclassOf<UAttributeSet> AttributeSetClass, FName AttributeName) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	if (!AttributeSetClass)
	{
		RaiseScriptError(TEXT("MakeGameplayAttribute needs an Attribute Set class, not None"));
		return FGameplayAttribute();
	}
	FProperty* Property = FindFProperty<FProperty>(AttributeSetClass.Get(), AttributeName);
	if (Property == nullptr || !FGameplayAttribute::IsSupportedProperty(Property))
	{
		RaiseScriptError(FString::Printf(TEXT("MakeGameplayAttribute: %s has no attribute named '%s' (GetGameplayAttributes lists them)"),
			*AttributeSetClass->GetName(), *AttributeName.ToString()));
		return FGameplayAttribute();
	}
	return FGameplayAttribute(Property);
}

TArray<FGameplayAttribute> UGameplayAbilitiesEditorSubsystem::GetGameplayAttributes(TSubclassOf<UAttributeSet> AttributeSetClass) const
{
	TArray<FGameplayAttribute> Attributes;
	if (!AttributeSetClass)
	{
		UE::GameplayAbilitiesEditor::Private::RaiseScriptError(TEXT("GetGameplayAttributes needs an Attribute Set class, not None"));
		return Attributes;
	}
	UAttributeSet::GetAttributesFromSetClass(AttributeSetClass, Attributes);
	return Attributes;
}

FString UGameplayAbilitiesEditorSubsystem::GetGameplayAttributeName(const FGameplayAttribute& Attribute) const
{
	return Attribute.IsValid() ? Attribute.GetName() : FString();
}

UClass* UGameplayAbilitiesEditorSubsystem::GetGameplayAttributeOwnerClass(const FGameplayAttribute& Attribute) const
{
	const FProperty* Property = Attribute.GetUProperty();
	if (Property == nullptr)
	{
		return nullptr;
	}
	// Not GetAttributeSetClass, which asserts when the property belongs to a struct, as a reference set from script can.
	UClass* OwnerClass = Property->GetOwnerClass();
	if (OwnerClass == nullptr)
	{
		UE::GameplayAbilitiesEditor::Private::RaiseScriptError(FString::Printf(TEXT("GetGameplayAttributeOwnerClass: the attribute's property %s belongs to %s, not to a class"),
			*Property->GetName(), *GetNameSafe(Property->GetOwnerStruct())));
	}
	return OwnerClass;
}

TArray<UGameplayEffectComponent*> UGameplayAbilitiesEditorSubsystem::GetGameplayEffectComponents(UObject* GameplayEffect) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	TArray<UGameplayEffectComponent*> Result;
	UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("GetGameplayEffectComponents"));
	if (TArray<TObjectPtr<UGameplayEffectComponent>>* Components = Effect ? GetComponents(*Effect, TEXT("GetGameplayEffectComponents")) : nullptr)
	{
		for (UGameplayEffectComponent* Component : *Components)
		{
			Result.Add(Component);
		}
	}
	return Result;
}

UGameplayEffectComponent* UGameplayAbilitiesEditorSubsystem::FindGameplayEffectComponent(UObject* GameplayEffect, TSubclassOf<UGameplayEffectComponent> ComponentClass) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("FindGameplayEffectComponent"));
	if (Effect == nullptr)
	{
		return nullptr;
	}
	if (!ComponentClass)
	{
		RaiseScriptError(TEXT("FindGameplayEffectComponent needs a Gameplay Effect component class, not None"));
		return nullptr;
	}
	return const_cast<UGameplayEffectComponent*>(Effect->FindComponent(ComponentClass));
}

UGameplayEffectComponent* UGameplayAbilitiesEditorSubsystem::AddGameplayEffectComponent(UObject* GameplayEffect, TSubclassOf<UGameplayEffectComponent> ComponentClass)
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, TEXT("AddGameplayEffectComponent"));
	TArray<TObjectPtr<UGameplayEffectComponent>>* Components = Effect ? GetComponents(*Effect, TEXT("AddGameplayEffectComponent")) : nullptr;
	if (Components == nullptr)
	{
		return nullptr;
	}
	if (!ComponentClass || ComponentClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		RaiseScriptError(FString::Printf(TEXT("AddGameplayEffectComponent needs a Gameplay Effect component class that can be instanced; got %s"),
			*GetNameSafe(ComponentClass.Get())));
		return nullptr;
	}

	FArrayProperty* ComponentsProperty = FindComponentsProperty();
	const FText Description = LOCTEXT("AddComponent", "Add Gameplay Effect Component");
	const FScopedTransaction Transaction(Description);
	const TArray<UGameplayEffect*> MatchingInstances = GatherInstancesWithSameValue(*Effect, *ComponentsProperty);

	// Subobjects of a class default object are matched to their archetype by name (by the undo buffer and by
	// UGameplayEffect::PostCDOCompiledFixupSubobjects too), and names are unique per outer only. So the new component's name must also be free in
	// every loaded object based on the effect: a component one of them added and removed earlier, still alive for undo, can hold it.
	TArray<UObject*> NameScope;
	if (Effect->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		Effect->GetArchetypeInstances(NameScope);
	}
	NameScope.Add(Effect);
	FName ComponentName;
	for (int32 Number = 0; ComponentName.IsNone(); ++Number)
	{
		const FName Candidate(ComponentClass->GetFName(), NAME_EXTERNAL_TO_INTERNAL(Number));
		if (!NameScope.ContainsByPredicate([&Candidate](UObject* Outer) { return StaticFindObjectFast(nullptr, Outer, Candidate) != nullptr; }))
		{
			ComponentName = Candidate;
		}
	}

	UGameplayEffectComponent* Component = nullptr;
	{
		FScopedGameplayEffectEdit Edit(*Effect, ComponentsProperty, Description);
		// As UGameplayEffect::AddComponent creates them, so a component of a class default object is an archetype like the details panel's.
		Component = NewObject<UGameplayEffectComponent>(Effect, ComponentClass, ComponentName, Effect->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional);
		Components->Add(Component);
	}

	// As the details panel does, the loaded Gameplay Effects whose components matched get the new component too: a copy of their own, named
	// like it so it is based on it, as the copies UGameplayEffect::PostCDOCompiledFixupSubobjects makes are.
	for (UGameplayEffect* Instance : MatchingInstances)
	{
		if (TArray<TObjectPtr<UGameplayEffectComponent>>* InstanceComponents = GetComponents(*Instance, TEXT("AddGameplayEffectComponent")))
		{
			FScopedGameplayEffectEdit InstanceEdit(*Instance, ComponentsProperty, Description);
			InstanceComponents->Add(NewObject<UGameplayEffectComponent>(Instance, ComponentClass, ComponentName,
				Instance->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional, Component));
		}
	}
	return Component;
}

void UGameplayAbilitiesEditorSubsystem::RemoveGameplayEffectComponent(UObject* GameplayEffect, UGameplayEffectComponent* Component)
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, TEXT("RemoveGameplayEffectComponent"));
	TArray<TObjectPtr<UGameplayEffectComponent>>* Components = Effect ? GetComponents(*Effect, TEXT("RemoveGameplayEffectComponent")) : nullptr;
	if (Components == nullptr)
	{
		return;
	}
	if (Component == nullptr || !Components->Contains(Component))
	{
		RaiseScriptError(FString::Printf(TEXT("RemoveGameplayEffectComponent: %s is not a component of %s (GetGameplayEffectComponents lists them)"),
			*GetNameSafe(Component), *Effect->GetName()));
		return;
	}
	// UGameplayEffect::PostCDOCompiledFixupSubobjects adds the components a parent lists back to a child class default object, so a child cannot
	// remove one it inherits. One the parent no longer lists is the child's own, and other Gameplay Effect objects are not fixed up.
	const UGameplayEffectComponent* Archetype = Cast<UGameplayEffectComponent>(Component->GetArchetype());
	const UGameplayEffect* ArchetypeOwner = Archetype ? Cast<UGameplayEffect>(Archetype->GetOuter()) : nullptr;
	if (Effect->HasAnyFlags(RF_ClassDefaultObject) && ArchetypeOwner && ListsComponent(*ArchetypeOwner, Archetype))
	{
		RaiseScriptError(FString::Printf(TEXT("RemoveGameplayEffectComponent: %s is inherited from %s; remove it from that Gameplay Effect instead"),
			*Component->GetName(), *GetNameSafe(Archetype->GetOuter())));
		return;
	}

	FArrayProperty* ComponentsProperty = FindComponentsProperty();
	const FText Description = LOCTEXT("RemoveComponent", "Remove Gameplay Effect Component");
	const FScopedTransaction Transaction(Description);
	// Identical lists hold the component at the same index.
	const int32 ComponentIndex = Components->Find(Component);
	for (UGameplayEffect* Instance : GatherInstancesWithSameValue(*Effect, *ComponentsProperty))
	{
		if (TArray<TObjectPtr<UGameplayEffectComponent>>* InstanceComponents = GetComponents(*Instance, TEXT("RemoveGameplayEffectComponent")))
		{
			FScopedGameplayEffectEdit InstanceEdit(*Instance, ComponentsProperty, Description);
			InstanceComponents->RemoveAt(ComponentIndex);
		}
	}

	FScopedGameplayEffectEdit Edit(*Effect, ComponentsProperty, Description);
	Components->RemoveAt(ComponentIndex);
}

TArray<FGameplayEffectAttributeCaptureDefinition> UGameplayAbilitiesEditorSubsystem::GetScopedModifierCaptureOptions(UObject* GameplayEffect, int32 ExecutionIndex) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	TArray<FGameplayEffectAttributeCaptureDefinition> Captures;
	const UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("GetScopedModifierCaptureOptions"));
	if (const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, TEXT("GetScopedModifierCaptureOptions")) : nullptr)
	{
		Calculation->GetValidScopedModifierAttributeCaptureDefinitions(Captures);
	}
	return Captures;
}

FGameplayTagContainer UGameplayAbilitiesEditorSubsystem::GetScopedModifierTemporaryVariableOptions(UObject* GameplayEffect, int32 ExecutionIndex) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	const UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("GetScopedModifierTemporaryVariableOptions"));
	const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, TEXT("GetScopedModifierTemporaryVariableOptions")) : nullptr;
	return Calculation ? Calculation->GetValidTransientAggregatorIdentifiers() : FGameplayTagContainer();
}

void UGameplayAbilitiesEditorSubsystem::SetScopedModifierCapturedAttribute(UObject* GameplayEffect, int32 ExecutionIndex, int32 ModifierIndex,
	const FGameplayAttribute& Attribute, EGameplayEffectAttributeCaptureSource Source, bool bSnapshot)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("SetScopedModifierCapturedAttribute");

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, FunctionName);
	const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, FunctionName) : nullptr;
	if (Calculation == nullptr || !IsValidScopedModifier(*Effect, ExecutionIndex, ModifierIndex, FunctionName))
	{
		return;
	}

	const FGameplayEffectAttributeCaptureDefinition Capture(Attribute, Source, bSnapshot);
	TArray<FGameplayEffectAttributeCaptureDefinition> Options;
	Calculation->GetValidScopedModifierAttributeCaptureDefinitions(Options);
	const int32 OptionIndex = Options.Find(Capture);
	if (OptionIndex == INDEX_NONE)
	{
		RaiseScriptError(FString::Printf(TEXT("%s: %s is not a capture %s offers for scoped modifiers (GetScopedModifierCaptureOptions lists them)"),
			FunctionName, *Capture.ToSimpleString(), *Calculation->GetClass()->GetName()));
		return;
	}

	SetScopedModifierBackingData(*Effect, ExecutionIndex, ModifierIndex, LOCTEXT("SetScopedModifierCapture", "Set Scoped Modifier Backing Data"),
		// The calculation's own capture definition, as the backing data list stores it: equality compares only the attribute's property.
		[&Option = Options[OptionIndex]](FGameplayEffectExecutionScopedModifierInfo& Modifier)
		{
			Modifier.AggregatorType = EGameplayEffectScopedModifierAggregatorType::CapturedAttributeBacked;
			Modifier.CapturedAttribute = Option;
			Modifier.TransientAggregatorIdentifier = FGameplayTag::EmptyTag;
		});
}

void UGameplayAbilitiesEditorSubsystem::SetScopedModifierTemporaryVariable(UObject* GameplayEffect, int32 ExecutionIndex, int32 ModifierIndex, FGameplayTag Identifier)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("SetScopedModifierTemporaryVariable");

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, FunctionName);
	const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, FunctionName) : nullptr;
	if (Calculation == nullptr || !IsValidScopedModifier(*Effect, ExecutionIndex, ModifierIndex, FunctionName))
	{
		return;
	}
	if (!Identifier.IsValid() || !Calculation->GetValidTransientAggregatorIdentifiers().HasTagExact(Identifier))
	{
		RaiseScriptError(FString::Printf(TEXT("%s: '%s' is not a temporary variable %s offers (GetScopedModifierTemporaryVariableOptions lists them)"),
			FunctionName, *Identifier.ToString(), *Calculation->GetClass()->GetName()));
		return;
	}

	SetScopedModifierBackingData(*Effect, ExecutionIndex, ModifierIndex, LOCTEXT("SetScopedModifierVariable", "Set Scoped Modifier Backing Data"),
		[&Identifier](FGameplayEffectExecutionScopedModifierInfo& Modifier)
		{
			Modifier.AggregatorType = EGameplayEffectScopedModifierAggregatorType::Transient;
			Modifier.CapturedAttribute = FGameplayEffectAttributeCaptureDefinition();
			Modifier.TransientAggregatorIdentifier = Identifier;
		});
}

TArray<FGameplayCueTranslationInfo> UGameplayAbilitiesEditorSubsystem::GetGameplayCueTranslations(FGameplayTag CueTag, bool bIncludePossibleTags) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	TArray<FGameplayCueTranslationInfo> Translations;
	if (!CueTag.MatchesTag(UGameplayCueSet::BaseGameplayCueTag()))
	{
		RaiseScriptError(FString::Printf(TEXT("GetGameplayCueTranslations needs a gameplay cue tag (one under %s); got '%s'"),
			*UGameplayCueSet::BaseGameplayCueTag().ToString(), *CueTag.ToString()));
		return Translations;
	}
	UGameplayCueManager* CueManager = UAbilitySystemGlobals::Get().GetGameplayCueManager();
	if (CueManager == nullptr)
	{
		RaiseScriptError(TEXT("GetGameplayCueTranslations: the project has no Gameplay Cue Manager"));
		return Translations;
	}

	// As the Gameplay Cue Editor does, build the table anew, so translators and tags added since the last build count.
	FGameplayCueTranslationManager& TranslationManager = CueManager->TranslationManager;
	if (bIncludePossibleTags)
	{
		TranslationManager.BuildTagTranslationTable_Forward();
	}
	else
	{
		TranslationManager.BuildTagTranslationTable();
	}

	// A translation carries the editor data of the rule that made it, whose ID is unique across all translators' rules.
	TMap<int32, UClass*> TranslatorByRuleID;
	for (const FNameSwapData& SwapData : TranslationManager.GetNameSwapData())
	{
		for (const FGameplayCueTranslationNameSwap& NameSwap : SwapData.NameSwaps)
		{
			TranslatorByRuleID.Add(NameSwap.EditorData.UniqueID, SwapData.ClassCDO ? SwapData.ClassCDO->GetClass() : nullptr);
		}
	}

	TArray<FName> TagPath = { CueTag.GetTagName() };
	AddTranslations_r(TranslationManager, CueTag.GetTagName(), TranslatorByRuleID, TagPath, Translations);

	// The table of all possible tags is for the editor only; leave the one the game translates with.
	if (bIncludePossibleTags)
	{
		TranslationManager.BuildTagTranslationTable();
	}
	return Translations;
}

TArray<FGameplayTagPropertyMappingInfo> UGameplayAbilitiesEditorSubsystem::GetGameplayTagPropertyMappings(UObject* Owner, FName MapPropertyName) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("GetGameplayTagPropertyMappings");

	TArray<FGameplayTagPropertyMappingInfo> Result;
	FStructProperty* MapProperty = nullptr;
	UObject* MapOwner = ResolvePropertyMapOwner(Owner, MapPropertyName, FunctionName, MapProperty);
	if (const TArray<FGameplayTagBlueprintPropertyMapping>* Mappings = MapOwner ? GetPropertyMappings(*MapOwner, *MapProperty, FunctionName) : nullptr)
	{
		for (const FGameplayTagBlueprintPropertyMapping& Mapping : *Mappings)
		{
			FGameplayTagPropertyMappingInfo& Info = Result.AddDefaulted_GetRef();
			Info.Tag = Mapping.TagToMap;
			Info.PropertyName = Mapping.PropertyName;
		}
	}
	return Result;
}

TArray<FName> UGameplayAbilitiesEditorSubsystem::GetGameplayTagPropertyMappingOptions(UObject* Owner, FName MapPropertyName) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	TArray<FName> Options;
	FStructProperty* MapProperty = nullptr;
	if (const UObject* MapOwner = ResolvePropertyMapOwner(Owner, MapPropertyName, TEXT("GetGameplayTagPropertyMappingOptions"), MapProperty))
	{
		for (const FProperty* Property : GetMappableProperties(*MapOwner->GetClass()))
		{
			Options.Add(Property->GetFName());
		}
	}
	return Options;
}

int32 UGameplayAbilitiesEditorSubsystem::AddGameplayTagPropertyMapping(UObject* Owner, FName MapPropertyName, FGameplayTag Tag, FName PropertyName)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("AddGameplayTagPropertyMapping");

	FStructProperty* MapProperty = nullptr;
	UObject* MapOwner = ResolvePropertyMapOwnerToEdit(Owner, MapPropertyName, FunctionName, MapProperty);
	const TArray<FGameplayTagBlueprintPropertyMapping>* Mappings = MapOwner ? GetPropertyMappings(*MapOwner, *MapProperty, FunctionName) : nullptr;
	if (Mappings == nullptr)
	{
		return INDEX_NONE;
	}
	if (!Tag.IsValid())
	{
		RaiseScriptError(FString::Printf(TEXT("%s needs a gameplay tag, not an empty one"), FunctionName));
		return INDEX_NONE;
	}
	const TArray<const FProperty*> Options = GetMappableProperties(*MapOwner->GetClass());
	const FProperty* const* Property = Options.FindByPredicate([PropertyName](const FProperty* Option) { return Option->GetFName() == PropertyName; });
	if (Property == nullptr)
	{
		RaiseScriptError(FString::Printf(TEXT("%s: '%s' is not a property the map of %s can update (GetGameplayTagPropertyMappingOptions lists them)"),
			FunctionName, *PropertyName.ToString(), *MapOwner->GetName()));
		return INDEX_NONE;
	}

	// The details panel allows it, but FGameplayTagBlueprintPropertyMap::GameplayTagEventCallback updates only the first entry for a tag.
	const int32 ExistingIndex = Mappings->IndexOfByPredicate([&Tag](const FGameplayTagBlueprintPropertyMapping& Mapping) { return Mapping.TagToMap == Tag; });
	if (ExistingIndex != INDEX_NONE)
	{
		RaiseScriptError(FString::Printf(TEXT("%s: entry %d of %s's %s already maps %s, and only the first entry for a tag is updated"),
			FunctionName, ExistingIndex, *MapOwner->GetName(), *MapPropertyName.ToString(), *Tag.ToString()));
		return INDEX_NONE;
	}

	// As FGameplayTagBlueprintPropertyMappingDetails::OnChangeProperty sets it; Initialize fills in PropertyToEdit at runtime.
	FGameplayTagBlueprintPropertyMapping NewMapping;
	NewMapping.TagToMap = Tag;
	NewMapping.PropertyName = (*Property)->GetFName();
	UBlueprint::GetGuidFromClassByFieldName<FProperty>((*Property)->GetOwnerClass(), NewMapping.PropertyName, NewMapping.PropertyGuid);

	const int32 NewIndex = Mappings->Num();
	EditPropertyMappings(*MapOwner, *MapProperty, LOCTEXT("AddPropertyMapping", "Add Gameplay Tag Blueprint Property Mapping"), FunctionName,
		[&NewMapping](TArray<FGameplayTagBlueprintPropertyMapping>& EditedMappings)
		{
			EditedMappings.Add(NewMapping);
		});
	return NewIndex;
}

void UGameplayAbilitiesEditorSubsystem::RemoveGameplayTagPropertyMapping(UObject* Owner, FName MapPropertyName, int32 Index)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("RemoveGameplayTagPropertyMapping");

	FStructProperty* MapProperty = nullptr;
	UObject* MapOwner = ResolvePropertyMapOwnerToEdit(Owner, MapPropertyName, FunctionName, MapProperty);
	const TArray<FGameplayTagBlueprintPropertyMapping>* Mappings = MapOwner ? GetPropertyMappings(*MapOwner, *MapProperty, FunctionName) : nullptr;
	if (Mappings == nullptr)
	{
		return;
	}
	if (!Mappings->IsValidIndex(Index))
	{
		RaiseScriptError(FString::Printf(TEXT("%s: Index %d is outside the %d entries of %s's %s"),
			FunctionName, Index, Mappings->Num(), *MapOwner->GetName(), *MapPropertyName.ToString()));
		return;
	}

	// Matching maps hold the entry at the same index.
	EditPropertyMappings(*MapOwner, *MapProperty, LOCTEXT("RemovePropertyMapping", "Remove Gameplay Tag Blueprint Property Mapping"), FunctionName,
		[Index](TArray<FGameplayTagBlueprintPropertyMapping>& EditedMappings)
		{
			EditedMappings.RemoveAt(Index);
		});
}

TArray<FGameplayCueTriggerKeyInfo> UGameplayAbilitiesEditorSubsystem::GetGameplayCueTriggerKeys(UMovieSceneGameplayCueTriggerSection* Section, EMovieSceneTimeUnit TimeUnit) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	TArray<FGameplayCueTriggerKeyInfo> Keys;
	const UMovieScene* MovieScene = nullptr;
	const FMovieSceneGameplayCueChannel* Channel = GetTriggerChannel(Section, TEXT("GetGameplayCueTriggerKeys"), MovieScene);
	if (Channel && MovieScene)
	{
		const TMovieSceneChannelData<const FMovieSceneGameplayCueKey> Data = Channel->GetData();
		const TArrayView<const FFrameNumber> Times = Data.GetTimes();
		const TArrayView<const FMovieSceneGameplayCueKey> Values = Data.GetValues();
		Keys.Reserve(Times.Num());
		for (int32 Index = 0; Index < Times.Num(); ++Index)
		{
			FGameplayCueTriggerKeyInfo& Key = Keys.AddDefaulted_GetRef();
			Key.Frame = TriggerTicksToFrame(*MovieScene, Times[Index], TimeUnit);
			Key.Value = Values[Index];
		}
	}
	return Keys;
}

int32 UGameplayAbilitiesEditorSubsystem::AddGameplayCueTriggerKey(UMovieSceneGameplayCueTriggerSection* Section, FFrameNumber Frame, const FMovieSceneGameplayCueKey& Value,
	EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("AddGameplayCueTriggerKey");

	const UMovieScene* MovieScene = nullptr;
	FMovieSceneGameplayCueChannel* Channel = GetTriggerChannelToEdit(Section, FunctionName, MovieScene);
	FFrameNumber Ticks;
	if (Channel == nullptr || Section == nullptr || MovieScene == nullptr || !IsValidTriggerKeyValue(Value, FunctionName)
		|| !TryTriggerFrameToTicks(*MovieScene, Frame, TimeUnit, *Section, FunctionName, Ticks))
	{
		return INDEX_NONE;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddGameplayCueTriggerKey", "Add Gameplay Cue Trigger Key"));
	Section->Modify();
	Section->ExpandToFrame(Ticks);
	// As UE::MovieScene::AddKeyToChannel, which Sequencer keys with: a key at the same time takes the value.
	TMovieSceneChannelData<FMovieSceneGameplayCueKey> Data = Channel->GetData();
	const int32 ExistingIndex = Data.FindKey(Ticks);
	if (ExistingIndex != INDEX_NONE)
	{
		Data.GetValues()[ExistingIndex] = Value;
		return ExistingIndex;
	}
	return Data.AddKey(Ticks, Value);
}

void UGameplayAbilitiesEditorSubsystem::SetGameplayCueTriggerKeyValue(UMovieSceneGameplayCueTriggerSection* Section, int32 Index, const FMovieSceneGameplayCueKey& Value)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("SetGameplayCueTriggerKeyValue");

	const UMovieScene* MovieScene = nullptr;
	FMovieSceneGameplayCueChannel* Channel = GetTriggerChannelToEdit(Section, FunctionName, MovieScene);
	if (Channel == nullptr || Section == nullptr
		|| !IsValidTriggerKeyIndex(*Channel, Index, *Section, FunctionName) || !IsValidTriggerKeyValue(Value, FunctionName))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetGameplayCueTriggerKeyValue", "Set Gameplay Cue Trigger Key"));
	Section->Modify();
	Channel->GetData().GetValues()[Index] = Value;
}

int32 UGameplayAbilitiesEditorSubsystem::SetGameplayCueTriggerKeyFrame(UMovieSceneGameplayCueTriggerSection* Section, int32 Index, FFrameNumber Frame,
	EMovieSceneTimeUnit TimeUnit)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("SetGameplayCueTriggerKeyFrame");

	const UMovieScene* MovieScene = nullptr;
	FMovieSceneGameplayCueChannel* Channel = GetTriggerChannelToEdit(Section, FunctionName, MovieScene);
	FFrameNumber Ticks;
	if (Channel == nullptr || Section == nullptr || MovieScene == nullptr || !IsValidTriggerKeyIndex(*Channel, Index, *Section, FunctionName)
		|| !TryTriggerFrameToTicks(*MovieScene, Frame, TimeUnit, *Section, FunctionName, Ticks))
	{
		return INDEX_NONE;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetGameplayCueTriggerKeyFrame", "Move Gameplay Cue Trigger Key"));
	Section->Modify();
	Section->ExpandToFrame(Ticks);
	// As SequencerHelpers::RemoveDuplicateKeys does when a key is dropped: other keys at the new time are removed, so a cue never triggers twice
	// there. Done by hand because MoveKey's bRemoveDuplicateKeys removes nothing with its default predicate.
	TMovieSceneChannelData<FMovieSceneGameplayCueKey> Data = Channel->GetData();
	const FKeyHandle MovedKey = Data.GetHandle(Index);
	TArray<FFrameNumber> TimesAtFrame;
	TArray<FKeyHandle> KeysAtFrame;
	Data.GetKeys(TRange<FFrameNumber>(Ticks, Ticks), &TimesAtFrame, &KeysAtFrame);
	KeysAtFrame.Remove(MovedKey);
	if (!KeysAtFrame.IsEmpty())
	{
		Data.DeleteKeys(KeysAtFrame);
	}
	return Data.MoveKey(Data.GetIndex(MovedKey), Ticks);
}

void UGameplayAbilitiesEditorSubsystem::RemoveGameplayCueTriggerKey(UMovieSceneGameplayCueTriggerSection* Section, int32 Index)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("RemoveGameplayCueTriggerKey");

	const UMovieScene* MovieScene = nullptr;
	FMovieSceneGameplayCueChannel* Channel = GetTriggerChannelToEdit(Section, FunctionName, MovieScene);
	if (Channel == nullptr || Section == nullptr || !IsValidTriggerKeyIndex(*Channel, Index, *Section, FunctionName))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveGameplayCueTriggerKey", "Remove Gameplay Cue Trigger Key"));
	Section->Modify();
	Channel->GetData().RemoveKey(Index);
}

#undef LOCTEXT_NAMESPACE
