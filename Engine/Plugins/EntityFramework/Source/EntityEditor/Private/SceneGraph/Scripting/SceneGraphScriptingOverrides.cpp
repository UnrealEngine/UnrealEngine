// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraph/Scripting/SceneGraphScriptingOverrides.h"

#include "Misc/NotNull.h"
#include "Misc/StringBuilder.h"
#include "SceneGraphEditorUtil.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

namespace UE::SceneGraphScripting
{
	static const TCHAR* OverriddenStateToString(const EOverriddenState State)
	{
		switch (State)
		{
		case EOverriddenState::NoOverrides: return TEXT("NoOverrides");
		case EOverriddenState::HasOverrides: return TEXT("HasOverrides");
		case EOverriddenState::AllOverridden: return TEXT("AllOverridden");
		case EOverriddenState::SubObjectsHasOverrides: return TEXT("SubObjectsHasOverrides");
		case EOverriddenState::Added: return TEXT("Added");
		}

		return TEXT("Unknown");
	}

	const TCHAR* OverriddenOperationToString(const EOverriddenPropertyOperation Operation)
	{
		switch (Operation)
		{
		case EOverriddenPropertyOperation::None: return TEXT("None");
		case EOverriddenPropertyOperation::Modified: return TEXT("Modified");
		case EOverriddenPropertyOperation::Replace: return TEXT("Replace");
		case EOverriddenPropertyOperation::Add: return TEXT("Add");
		case EOverriddenPropertyOperation::Remove: return TEXT("Remove");
		case EOverriddenPropertyOperation::SubObjectsShadowing: return TEXT("SubObjectsShadowing");
		case EOverriddenPropertyOperation::Externalized: return TEXT("Externalized");
		}

		return TEXT("Unknown");
	}

	TOptional<ESceneGraphOverrideOperation> ToSceneGraphOverrideOperation(const EOverriddenPropertyOperation Operation)
	{
		switch (Operation)
		{
		case EOverriddenPropertyOperation::Modified: return ESceneGraphOverrideOperation::Modified;
		case EOverriddenPropertyOperation::Replace: return ESceneGraphOverrideOperation::Replace;
		case EOverriddenPropertyOperation::Add: return ESceneGraphOverrideOperation::Add;
		case EOverriddenPropertyOperation::Remove: return ESceneGraphOverrideOperation::Remove;
		case EOverriddenPropertyOperation::SubObjectsShadowing: return ESceneGraphOverrideOperation::SubObjectsShadowing;
		case EOverriddenPropertyOperation::Externalized: return ESceneGraphOverrideOperation::Externalized;
		default: return TOptional<ESceneGraphOverrideOperation>();
		}
	}

	const FOverriddenPropertySet* GetUsableOverrides(const UObject* Object)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		return Object && Manager && Manager->IsEnabled(Object) ? Manager->GetOverriddenProperties(Object) : nullptr;
	}

	FString GetRootOverrideOperation(const UObject* Object)
	{
		const FOverriddenPropertySet* Set = GetUsableOverrides(Object);
		return Set ? OverriddenOperationToString(Set->GetRootOverriddenPropertyNode().GetOperation()) : TEXT("NotTracked");
	}

	EOverriddenPropertyOperation GetPropertyOverrideOperation(const FOverriddenPropertySet& Set, const FProperty* Property)
	{
		const FPropertyVisitorPath Path{FPropertyVisitorInfo(Property)};
		return Set.GetOverriddenPropertyOperation(Path.GetRootIterator());
	}

	/**
	 * The caller-facing path of a property: property names joined by dots, and a container element as its exported text,
	 * the same text the override system keys a map element by. An element is only ever the last segment.
	 */
	static FString BuildOverridePath(const FPropertyVisitorPath& Path, const FString& ElementText)
	{
		TStringBuilder<256> Builder;
		const int32 Num = Path.Num();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FPropertyVisitorInfo& Info = Path.GetPath()[Index];
			switch (Info.PropertyInfo)
			{
			case EPropertyVisitorInfoType::None:
			case EPropertyVisitorInfoType::StaticArrayIndex:
				if (Builder.Len() > 0)
				{
					Builder.Append(TEXT("."));
				}
				Builder.Append(Info.Property->GetName());
				break;
			default:
				Builder.Append(TEXT("."));
				Builder.Append(ElementText);
				break;
			}
		}
		return Builder.ToString();
	}

	bool IsSerializationBookkeeping(const ESceneGraphOverrideOperation Operation)
	{
		return Operation == ESceneGraphOverrideOperation::SubObjectsShadowing || Operation == ESceneGraphOverrideOperation::Externalized;
	}

	int32 CountLeafOverrides(const TArray<FSceneGraphOverrideEntry>& InEntries)
	{
		int32 Count = 0;
		for (const FSceneGraphOverrideEntry& Entry : InEntries)
		{
			Count += !Entry.bIntermediate && !IsSerializationBookkeeping(Entry.Operation) ? 1 : 0;
		}

		return Count;
	}

	void SetTopLevelProperty(FSceneGraphOverrideEntry& Entry, const FProperty& Property)
	{
		Entry.bTopLevelPropertyResolved = true;
		Entry.DisplayName = UE::SceneGraphEditorUtil::GetUserFacingPropertyDisplayName(TNotNull<const FProperty*>(&Property));
		Entry.bTopLevelTransient = Property.HasAnyPropertyFlags(CPF_Transient);
		Entry.bTopLevelDuplicateTransient = Property.HasAnyPropertyFlags(CPF_DuplicateTransient);
		Entry.bTopLevelSkipSerialization = Property.HasAnyPropertyFlags(CPF_SkipSerialization);
		Entry.bTopLevelAlwaysOverridden = Property.HasAnyPropertyFlags(CPF_ExperimentalAlwaysOverriden);
	}

	void DescribeOverrides(UObject* InObject, FString& OutState, TArray<FSceneGraphOverrideEntry>& OutEntries)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		if (Manager == nullptr || InObject == nullptr || Manager->IsEnabled(InObject) == false)
		{
			OutState = TEXT("NotOverridable");
			return;
		}

		OutState = OverriddenStateToString(Manager->GetOverriddenState(InObject));
		if (Manager->GetOverriddenProperties(InObject) == nullptr)
		{
			return;
		}

		const int32 Begin = OutEntries.Num();
		InObject->GetClass()->Visit(InObject, [Manager, InObject, &OutEntries](const FPropertyVisitorContext& Context)
		{
			const FPropertyVisitorInfo& Info = Context.Path.Top();
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Info.Property);

			// A static array is one node and a map pair is keyed by its key, so these callbacks would repeat a node already visited.
			if ((Info.PropertyInfo == EPropertyVisitorInfoType::StaticArrayIndex && Info.Index > 0) || Info.PropertyInfo == EPropertyVisitorInfoType::MapValue)
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			// Only a path ending on a recorded node is an override. The manager also answers Replace for an always-overridden
			// property that has no node, and answers the parent's operation as inherited below a Replace; neither is listed.
			bool bInherited = false;
			const FOverriddenPropertyNode* EndNode = nullptr;
			Manager->GetOverriddenPropertyOperation(InObject, Context.Path, &bInherited, &EndNode);
			if (bInherited || EndNode == nullptr)
			{
				return EPropertyVisitorControlFlow::StepOver;
			}
			const EOverriddenPropertyOperation Recorded = EndNode->GetOperation();
			const TOptional<ESceneGraphOverrideOperation> Operation = ToSceneGraphOverrideOperation(Recorded);
			if (!Operation.IsSet())
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			const bool bContainerElement = Info.PropertyInfo != EPropertyVisitorInfoType::None && Info.PropertyInfo != EPropertyVisitorInfoType::StaticArrayIndex;
			FString ElementText;
			if (bContainerElement)
			{
				Info.Property->ExportTextItem_Direct(ElementText, Context.Data.PropertyData, /*DefaultValue*/ nullptr, /*Parent*/ nullptr, PPF_None);
			}
			UObject* ElementObject = ObjectProperty && bContainerElement ? ObjectProperty->GetObjectPropertyValue(Context.Data.PropertyData) : nullptr;

			FSceneGraphOverrideEntry& Entry = OutEntries.AddDefaulted_GetRef();
			Entry.Object = InObject;
			Entry.PropertyPath = BuildOverridePath(Context.Path, ElementText);
			Entry.Operation = Operation.GetValue();
			Entry.SubObject = ElementObject;
			const FProperty& TopLevel = *Context.Path.GetPath()[0].Property;
			Entry.TopLevelProperty = TopLevel.GetName();
			SetTopLevelProperty(Entry, TopLevel);

			// Nothing below a Replace, another object or a container element is listed, so an element is always the last segment.
			const bool bDescend = !ObjectProperty && !bContainerElement && Recorded != EOverriddenPropertyOperation::Replace;
			return bDescend ? EPropertyVisitorControlFlow::StepInto : EPropertyVisitorControlFlow::StepOver;
		});

		// The visit is depth-first, so an entry's listed descendants follow it directly. An entry with none is the change
		// itself, whatever the recorded node holds below it, which keeps the leaf count equal to the entries a caller can see.
		for (int32 Index = Begin; Index < OutEntries.Num(); ++Index)
		{
			OutEntries[Index].bIntermediate = Index + 1 < OutEntries.Num() && OutEntries[Index + 1].PropertyPath.StartsWith(OutEntries[Index].PropertyPath + TEXT("."));
		}
	}

	/**
	 * Stopping at InBase keeps the engine plumbing (owner pointers, notification state, the entity's own owned-entities
	 * array) out of the answer and leaves what the Verse class actually authored. Verse mangles field names as
	 * "__verse_0x<hash>_<Name>"; Name is the tail.
	 */
	void DescribeProperties(const UObject* InObject, const UClass* InBase, TArray<FSceneGraphPropertyValue>& OutProperties)
	{
		if (InObject == nullptr)
		{
			return;
		}

		for (TFieldIterator<FProperty> It(InObject->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			const FProperty* Property = *It;
			const UClass* OwnerClass = Property->GetOwnerClass();
			if (OwnerClass == nullptr || OwnerClass->IsChildOf(InBase) == false || OwnerClass == InBase)
			{
				continue;
			}

			if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient))
			{
				continue;
			}

			FSceneGraphPropertyValue& Value = OutProperties.AddDefaulted_GetRef();
			Value.RawName = Property->GetName();
			Value.Type = Property->GetCPPType();

			// "__verse_0xC6DF029C_AlwaysRelevant" -> "AlwaysRelevant"
			Value.Name = Value.RawName;
			const FStringView VerseManglingPrefix = TEXTVIEW("__verse_0x");
			if (Value.Name.StartsWith(VerseManglingPrefix))
			{
				int32 Underscore = INDEX_NONE;
				if (Value.Name.RightChop(VerseManglingPrefix.Len()).FindChar(TEXT('_'), Underscore))
				{
					Value.Name = Value.Name.RightChop(10 + Underscore + 1);
				}
			}

			// The parent argument only scopes relative object paths in the exported text; ExportText does not write to it.
			Property->ExportText_InContainer(0, Value.Value, InObject, InObject, const_cast<UObject*>(InObject), PPF_None);

			const FOverriddenPropertySet* Set = GetUsableOverrides(InObject);
			Value.bOverrideStateKnown = Set != nullptr;
			const EOverriddenPropertyOperation Operation = Set ? GetPropertyOverrideOperation(*Set, Property) : EOverriddenPropertyOperation::None;
			Value.OverrideOperation = Set ? OverriddenOperationToString(Operation) : TEXT("NotTracked");
			Value.bOverridden = Operation != EOverriddenPropertyOperation::None;
		}
	}

	int32 CountPlacementOverrides(const UObject* Object, const TArray<FSceneGraphOverrideEntry>& Overrides)
	{
		if (!Object->IsA<verse::transform_component>())
		{
			return 0;
		}
		static const FString LocalName = ::Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal")).ToString();
		static const FString GlobalName = ::Verse::Names::VersePropToUEFName(TEXT("GlobalTransformInternal")).ToString();
		int32 Count = 0;
		for (const FSceneGraphOverrideEntry& Entry : Overrides)
		{
			FString TopProperty;
			if (!Entry.PropertyPath.Split(TEXT("."), &TopProperty, nullptr))
			{
				TopProperty = Entry.PropertyPath;
			}
			Count += !Entry.bIntermediate && (TopProperty == LocalName || TopProperty == GlobalName) ? 1 : 0;
		}
		return Count;
	}

	// The details panel's filter can drop every child, and the entry is then the change.
	void MarkIntermediateOverrides(TArray<FSceneGraphOverrideEntry>& Entries, const TArray<const FProperty*>& EntryProperties)
	{
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			FSceneGraphOverrideEntry& Entry = Entries[Index];
			if (Entry.Operation != ESceneGraphOverrideOperation::Modified)
			{
				continue;
			}
			const FStructProperty* StructProperty = CastField<FStructProperty>(EntryProperties[Index]);
			for (int32 Other = 0; Other < Entries.Num() && !Entry.bIntermediate; ++Other)
			{
				if (Other == Index || Entries[Other].Object != Entry.Object)
				{
					continue;
				}
				const bool bMember = StructProperty && EntryProperties[Other]->GetOwnerStruct() == StructProperty->Struct.Get();
				const bool bElement = EntryProperties[Other] == EntryProperties[Index] && Entries[Other].SubObject != nullptr;
				Entry.bIntermediate = bMember || bElement;
			}
		}
	}

	void CountRootOverrides(FSceneGraphPackingPlacement& Placement, UObject* Object)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		if (!IsValid(Object) || Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad) || !Manager || !Manager->IsEnabled(Object))
		{
			++Placement.NumRootUntrackedObjects;
			return;
		}
		FString State;
		TArray<FSceneGraphOverrideEntry> Overrides;
		DescribeOverrides(Object, State, Overrides);
		Placement.NumRootOverrides += CountLeafOverrides(Overrides);
		Placement.NumRootPlacementOverrides += CountPlacementOverrides(Object, Overrides);
		if (const FOverriddenPropertySet* Set = Manager->GetOverriddenProperties(Object))
		{
			const EOverriddenPropertyOperation Operation = Set->GetRootOverriddenPropertyNode().GetOperation();
			Placement.NumRootWholeObjectOverrides += Operation != EOverriddenPropertyOperation::None && Operation != EOverriddenPropertyOperation::Modified ? 1 : 0;
		}
	}
}
