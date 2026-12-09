// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "ReferenceValueTestTypes.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "SceneGraphUtil.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverrideEventHelper.h"
#include "UObject/ReferenceValueType.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

/**
 * Tests for reference value types of objects in prefabs, and how the details panel presents them.
 *
 * Verse outers the entries constructed by the test component's archetype to the entity CDO rather than to the component, so in a prefab
 * they are instanced at the root level alongside the component. The details panel is expected to classify them by reference value type
 * (UE::GetReferenceValueType) and show values internal to the prefab as instances, not as references.
 */
namespace FReferenceValueEditorTests
{
	static constexpr double EditedValue = 6.0;

	static FProperty* FindVerseProperty(const UStruct* Struct, const TCHAR* VerseName)
	{
		return Struct ? Struct->FindPropertyByName(Verse::Names::VersePropToUEFName(VerseName)) : nullptr;
	}

	static UObject* GetObjectValue(const UObject* Container, const TCHAR* VerseName)
	{
		const FObjectPropertyBase* Property = Container ? CastField<FObjectPropertyBase>(FindVerseProperty(Container->GetClass(), VerseName)) : nullptr;
		return Property ? Property->GetObjectPropertyValue_InContainer(Container) : nullptr;
	}

	static bool SetObjectValue(UObject* Container, const TCHAR* VerseName, UObject* Value)
	{
		const FObjectPropertyBase* Property = Container ? CastField<FObjectPropertyBase>(FindVerseProperty(Container->GetClass(), VerseName)) : nullptr;
		if (!Property)
		{
			return false;
		}
		Property->SetObjectPropertyValue_InContainer(Container, Value);
		return true;
	}

	static const TCHAR* ReferenceValueTypeToString(UE::EReferenceValueType Type)
	{
		switch (Type)
		{
		case UE::EReferenceValueType::Owned:
			return TEXT("Owned");
		case UE::EReferenceValueType::Internal:
			return TEXT("Internal");
		case UE::EReferenceValueType::External:
			return TEXT("External");
		}
		return TEXT("Unknown");
	}

	static TArray<UObject*> GetObjectArray(const UObject* Container, const TCHAR* VerseName)
	{
		TArray<UObject*> Entries;
		const FArrayProperty* ArrayProperty = Container ? CastField<FArrayProperty>(FindVerseProperty(Container->GetClass(), VerseName)) : nullptr;
		const FObjectPropertyBase* InnerProperty = ArrayProperty ? CastField<FObjectPropertyBase>(ArrayProperty->Inner) : nullptr;
		if (InnerProperty)
		{
			FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Container));
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				Entries.Add(InnerProperty->GetObjectPropertyValue(Helper.GetRawPtr(Index)));
			}
		}
		return Entries;
	}

	static bool SetObjectArray(UObject* Container, const TCHAR* VerseName, const TArray<UObject*>& Values)
	{
		const FArrayProperty* ArrayProperty = Container ? CastField<FArrayProperty>(FindVerseProperty(Container->GetClass(), VerseName)) : nullptr;
		const FObjectPropertyBase* InnerProperty = ArrayProperty ? CastField<FObjectPropertyBase>(ArrayProperty->Inner) : nullptr;
		if (!InnerProperty)
		{
			return false;
		}
		FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Container));
		Helper.Resize(Values.Num());
		for (int32 Index = 0; Index < Values.Num(); ++Index)
		{
			InnerProperty->SetObjectPropertyValue(Helper.GetRawPtr(Index), Values[Index]);
		}
		return true;
	}

	static TArray<UObject*> GetEntries(const UObject* Component)
	{
		return GetObjectArray(Component, TEXT("Entries"));
	}

	static TArray<UObject*> GetNestedEntries(const UObject* Component)
	{
		return GetObjectArray(Component, TEXT("NestedEntries"));
	}

	static bool TryGetEntryValue(const UObject* Entry, double& OutValue)
	{
		const FDoubleProperty* Property = Entry ? CastField<FDoubleProperty>(FindVerseProperty(Entry->GetClass(), TEXT("Value"))) : nullptr;
		if (!Property)
		{
			return false;
		}
		OutValue = Property->GetPropertyValue_InContainer(Entry);
		return true;
	}

	// Property paths use unmangled Verse names, e.g. "Entries[1].Value".
	struct FPropertyEditorView
	{
		TSharedPtr<IPropertyRowGenerator> Generator;
		TMap<FString, TSharedPtr<IPropertyHandle>> Handles;

		TSharedPtr<IPropertyHandle> Find(const TCHAR* Path) const
		{
			const TSharedPtr<IPropertyHandle>* Handle = Handles.Find(Path);
			return Handle ? *Handle : nullptr;
		}
	};

	static FString GetPathSegment(const TSharedPtr<IPropertyHandle>& Handle)
	{
		const FProperty* Property = Handle.IsValid() ? Handle->GetProperty() : nullptr;
		if (!Property)
		{
			return FString();
		}

		const int32 ArrayIndex = Handle->GetIndexInArray();
		if (ArrayIndex != INDEX_NONE)
		{
			return FString::Printf(TEXT("[%d]"), ArrayIndex);
		}

		FString Name = Property->GetName();
		static const FString ManglePrefix = TEXT("__verse_0x");
		if (Name.StartsWith(ManglePrefix))
		{
			const int32 NameStart = Name.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, ManglePrefix.Len());
			if (NameStart != INDEX_NONE)
			{
				Name.RightChopInline(NameStart + 1);
			}
		}
		return Name;
	}

	static void CollectHandles(const TSharedRef<IDetailTreeNode>& Node, const FString& ParentPath, TMap<FString, TSharedPtr<IPropertyHandle>>& OutHandles, int32 Depth)
	{
		if (Depth > 16)
		{
			return;
		}

		FString Path = ParentPath;
		const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
		const FString Segment = GetPathSegment(Handle);
		if (!Segment.IsEmpty())
		{
			Path = Path.IsEmpty() || Segment.StartsWith(TEXT("[")) ? Path + Segment : Path + TEXT(".") + Segment;
			OutHandles.Add(Path, Handle);
		}

		TArray<TSharedRef<IDetailTreeNode>> Children;
		Node->GetChildren(Children, /*bInIgnoreVisibility*/ true);
		for (const TSharedRef<IDetailTreeNode>& Child : Children)
		{
			CollectHandles(Child, Path, OutHandles, Depth + 1);
		}
	}

	static FPropertyEditorView MakePropertyEditorView(UObject* RootObject)
	{
		FPropertyEditorView View;
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		View.Generator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
		View.Generator->SetObjects({ RootObject });
		for (const TSharedRef<IDetailTreeNode>& Root : View.Generator->GetRootTreeNodes())
		{
			CollectHandles(Root, FString(), View.Handles, 0);
		}
		return View;
	}

	BEGIN_DEFINE_SPEC(FReferenceValueEditorTestFixture, "SceneGraph.EditorWorkflows.ReferenceValues", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TArray<UObject*> Assets;
		UEntityPrefab* Prefab = nullptr;
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		IConsoleVariable* TedsUiOverrideCVar = nullptr;
		bool bPreviousTedsUiOverride = false;

		UObject* GetPrefabCDO() const
		{
			return Prefab && Prefab->GeneratedClass ? Prefab->GeneratedClass->GetDefaultObject() : nullptr;
		}

		UObject* GetComponent() const
		{
			return GetObjectValue(GetPrefabCDO(), TEXT("TestComponent"));
		}

		TArray<UObject*> GetTemplateEntries() const
		{
			const UObject* VerseCDO = verse::reference_value_test_entity::StaticClass()->GetDefaultObject();
			return GetEntries(GetObjectValue(VerseCDO, TEXT("TestComponent")));
		}

		TArray<UObject*> GetEntityReferences() const
		{
			return GetObjectArray(GetComponent(), TEXT("EntityReferences"));
		}

		// Returns the entity that the prefab's component references, if it was remapped to the entity within the prefab.
		UObject* GetReferencedEntity()
		{
			if (!TestNotNull(TEXT("Prefab component"), GetComponent()))
			{
				return nullptr;
			}
			const TArray<UObject*> References = GetEntityReferences();
			if (!TestEqual(TEXT("Entity reference count"), References.Num(), 1) || !TestNotNull(TEXT("EntityReferences[0]"), References[0]))
			{
				return nullptr;
			}
			UObject* Referenced = References[0];
			AddInfo(FString::Printf(TEXT("EntityReferences[0]: %s"), *Referenced->GetPathName()));
			if (!TestTrue(TEXT("EntityReferences[0] references an entity within the prefab"), Referenced->IsIn(GetPrefabCDO()))
				|| !TestFalse(TEXT("EntityReferences[0] is not outered to the component"), Referenced->IsIn(GetComponent())))
			{
				return nullptr;
			}
			return Referenced;
		}

		void CompilePrefab()
		{
			FKismetEditorUtilities::CompileBlueprint(Prefab, EBlueprintCompileOptions::SkipSave);
		}

		void ExpectEntryValue(const FString& What, const UObject* Entry, double Expected)
		{
			double Value = 0.0;
			if (TestTrue(What + TEXT(" has a value"), TryGetEntryValue(Entry, Value)))
			{
				TestEqual(What, Value, Expected);
			}
		}

		// Value edits are recorded the same way as in the other prefab tests (set the value, then send the override events with explicit
		// container indices) rather than through a property handle. A property handle edit notifies each outer object with an
		// FEditPropertyChain, which carries no container indices, so overridable serialization cannot forward the pre-edit notification through
		// an object array element and logs a warning. That happens for any object array element edited through an outer object (it does not
		// depend on how the element is outered), so it is not specific to these tests.
		void SetEntryValue(UObject* Entry, double Value, UObject* Owner = nullptr, FProperty* OwnerProperty = nullptr, int32 OwnerArrayIndex = INDEX_NONE)
		{
			FDoubleProperty* ValueProperty = Entry ? CastField<FDoubleProperty>(FindVerseProperty(Entry->GetClass(), TEXT("Value"))) : nullptr;
			if (!ValueProperty)
			{
				AddError(TEXT("Expected 'Entry Value property' to be not null."));
				return;
			}
			ValueProperty->SetPropertyValue_InContainer(Entry, Value);

			{
				FEditPropertyChain Chain;
				Chain.AddTail(ValueProperty);
				Chain.SetActiveMemberPropertyNode(ValueProperty);
				UE::SendOverridePropertyEvent(Entry, FPropertyChangedEvent(ValueProperty, EPropertyChangeType::ValueSet), Chain);
			}

			if (Owner && OwnerProperty)
			{
				FEditPropertyChain Chain;
				Chain.AddTail(OwnerProperty);
				Chain.AddTail(ValueProperty);
				Chain.SetActiveMemberPropertyNode(OwnerProperty);
				FPropertyChangedEvent Event(ValueProperty, EPropertyChangeType::ValueSet);
				TArray<TMap<FPropertyChangeEventContainerKey, int32>> ArrayIndices;
				if (OwnerArrayIndex != INDEX_NONE)
				{
					ArrayIndices.AddDefaulted_GetRef().Add(OwnerProperty, OwnerArrayIndex);
					Event.SetArrayIndexPerObject(ArrayIndices);
					Event.ObjectIteratorIndex = 0;
				}
				UE::SendOverridePropertyEvent(Owner, Event, Chain);
			}
		}

		void SetComponentEntryValue(int32 Index, double Value)
		{
			UObject* Component = GetComponent();
			const TArray<UObject*> Entries = GetEntries(Component);
			if (TestTrue(FString::Printf(TEXT("Entries[%d] exists"), Index), Entries.IsValidIndex(Index)))
			{
				SetEntryValue(Entries[Index], Value, Component, FindVerseProperty(Component->GetClass(), TEXT("Entries")), Index);
			}
		}

		void ExpectReferenceValueType(const FString& What, const UObject* Holder, const UObject* Value, UE::EReferenceValueType Expected)
		{
			if (TestNotNull(What + TEXT(" holder"), Holder) && TestNotNull(What + TEXT(" value"), Value))
			{
				TestEqual(What, FString(ReferenceValueTypeToString(UE::GetReferenceValueType(Holder, Value))), FString(ReferenceValueTypeToString(Expected)));
			}
		}

		// Points NestedEntries[0].Child at Entries[0], so that an entry held by the component is also referenced by another holder in the prefab.
		// Returns the nested entry, which is the other holder.
		UObject* ReferenceEntryFromNestedEntry()
		{
			UObject* Component = GetComponent();
			const TArray<UObject*> Entries = GetEntries(Component);
			const TArray<UObject*> NestedEntries = GetNestedEntries(Component);
			if (!TestEqual(TEXT("Entry count"), Entries.Num(), 2) || !TestEqual(TEXT("Nested entry count"), NestedEntries.Num(), 1)
				|| !TestTrue(TEXT("Set NestedEntries[0].Child to Entries[0]"), SetObjectValue(NestedEntries[0], TEXT("Child"), Entries[0])))
			{
				return nullptr;
			}
			return NestedEntries[0];
		}

		// Matches SDetailSingleItemRow's Copy, which exports the value as text.
		FString CopyValue(UObject* RootObject, const TCHAR* Path)
		{
			FString Value;
			const FPropertyEditorView View = MakePropertyEditorView(RootObject);
			const TSharedPtr<IPropertyHandle> Handle = View.Find(Path);
			if (TestTrue(FString::Printf(TEXT("%s handle to copy from"), Path), Handle.IsValid()))
			{
				Handle->GetValueAsFormattedString(Value);
			}
			return Value;
		}

		// Matches SDetailSingleItemRow's Paste, which imports the text with EPropertyValueSetFlags::InstanceObjects.
		bool PasteValue(UObject* RootObject, const TCHAR* Path, const FString& Value)
		{
			const FPropertyEditorView View = MakePropertyEditorView(RootObject);
			const TSharedPtr<IPropertyHandle> Handle = View.Find(Path);
			if (!TestTrue(FString::Printf(TEXT("%s handle to paste into"), Path), Handle.IsValid()))
			{
				return false;
			}
			return TestTrue(FString::Printf(TEXT("Paste into %s succeeded"), Path), Handle->SetValueFromFormattedString(Value, EPropertyValueSetFlags::InstanceObjects) == FPropertyAccess::Success);
		}

		// Expects Entries[TargetIndex] of the prefab's component to be a copy of the source: a distinct object within the prefab, with the source's
		// value. Compiling the prefab reinstances its CDO, so the source is identified by path before the paste (and by the other entries after it).
		void ExpectPastedCopy(int32 TargetIndex, const FString& SourcePath, double ExpectedValue)
		{
			const TArray<UObject*> Entries = GetEntries(GetComponent());
			if (!TestTrue(FString::Printf(TEXT("Entries[%d] exists after paste"), TargetIndex), Entries.IsValidIndex(TargetIndex)))
			{
				return;
			}
			const UObject* Pasted = Entries[TargetIndex];
			AddInfo(FString::Printf(TEXT("Source: %s, pasted Entries[%d]: %s"), *SourcePath, TargetIndex, *GetPathNameSafe(Pasted)));
			if (!TestNotNull(TEXT("Pasted entry"), Pasted))
			{
				return;
			}
			for (int32 Index = 0; Index < Entries.Num(); ++Index)
			{
				if (Index != TargetIndex)
				{
					TestTrue(FString::Printf(TEXT("Pasted entry is not shared with Entries[%d]"), Index), Pasted != Entries[Index]);
				}
			}
			TestTrue(TEXT("Pasted entry is a copy, not a reference to the source"), Pasted->GetPathName() != SourcePath);
			TestTrue(TEXT("Pasted entry is within the prefab"), Pasted->IsIn(GetPrefabCDO()));
			ExpectEntryValue(TEXT("Pasted entry value"), Pasted, ExpectedValue);
			TestTrue(TEXT("Pasted entry is still editable inline"), MakePropertyEditorView(GetComponent()).Find(*FString::Printf(TEXT("Entries[%d].Value"), TargetIndex)).IsValid());
		}
	END_DEFINE_SPEC(FReferenceValueEditorTestFixture)

	void FReferenceValueEditorTestFixture::Define()
	{
		BeforeEach([this]()
		{
			// Without the TEDS UI override every dynamically instanced node is edit-inline, so the reference vs instance distinction only shows with it enabled.
			TedsUiOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.UI.PropertyEditorOverride"));
			if (TedsUiOverrideCVar)
			{
				bPreviousTedsUiOverride = TedsUiOverrideCVar->GetBool();
				TedsUiOverrideCVar->Set(true, ECVF_SetByCode);
			}

			const FString Name = TEXT("ReferenceValuePrefab_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			Prefab = UE::SceneGraphUtil::CreatePrefabOfType(TSubclassOf<verse::entity>(verse::reference_value_test_entity::StaticClass()), Name, FString(TEXT("/Game")) / Name);
			if (TestNotNull(TEXT("Prefab"), Prefab))
			{
				Assets.Add(Prefab);
				TestNotNull(TEXT("Prefab component"), GetComponent());
			}
		});

		AfterEach([this]()
		{
			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();
			Prefab = nullptr;

			if (TedsUiOverrideCVar)
			{
				TedsUiOverrideCVar->Set(bPreviousTedsUiOverride, ECVF_SetByCode);
				TedsUiOverrideCVar = nullptr;
			}
		});

		Describe("Details panel", [this]()
		{
			It("Archetype-instanced entries live at the root level of the prefab", [this]()
			{
				const TArray<UObject*> Entries = GetEntries(GetComponent());
				if (TestEqual(TEXT("Entry count"), Entries.Num(), 2))
				{
					TestFalse(TEXT("Entries[0] is not outered to the component"), Entries[0]->IsIn(GetComponent()));
					TestTrue(TEXT("Entries[0] is instanced into the prefab"), Entries[0]->IsIn(GetPrefabCDO()));
				}
			});

			It("Shows archetype-instanced entries as editable instances", [this]()
			{
				const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
				for (const TCHAR* Path : { TEXT("Entries[0].Value"), TEXT("Entries[1].Value") })
				{
					const TSharedPtr<IPropertyHandle> Handle = View.Find(Path);
					if (TestTrue(FString::Printf(TEXT("%s is exposed in the details panel"), Path), Handle.IsValid()))
					{
						TestFalse(FString::Printf(TEXT("%s is editable"), Path), Handle->IsEditConst());
					}
				}
			});

			It("Records edits as overrides on the entry", [this]()
			{
				SetComponentEntryValue(1, EditedValue);
				CompilePrefab();

				const TArray<UObject*> Entries = GetEntries(GetComponent());
				if (TestEqual(TEXT("Entry count"), Entries.Num(), 2))
				{
					ExpectEntryValue(TEXT("Entries[1] after edit"), Entries[1], EditedValue);
					TestTrue(TEXT("Entries[1] has overrides"), FOverridableManager::Get().GetOverriddenState(Entries[1]) != EOverriddenState::NoOverrides);
					ExpectEntryValue(TEXT("Entries[0] is unaffected"), Entries[0], 2.0);
				}
			});
		});

		// A placed instance of the prefab is not an archetype itself, so its entries resolve through the prefab's entries to the Verse templates.
		Describe("Placed instance", [this]()
		{
			BeforeEach([this]()
			{
				TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			});

			AfterEach([this]()
			{
				TestContext.Reset();
			});

			It("Shows archetype-instanced entries of a placed prefab instance as editable instances", [this]()
			{
				UClass* PrefabClass = Prefab ? Prefab->GeneratedClass.Get() : nullptr;
				if (!PrefabClass)
				{
					AddError(TEXT("Expected 'Prefab generated class' to be not null."));
					return;
				}
				verse::entity* Placed = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld, TSubclassOf<verse::entity>(PrefabClass)).SetEntityName(TEXT("PlacedInstance")));
				if (!TestNotNull(TEXT("Placed instance"), Placed))
				{
					return;
				}
				UObject* PlacedComponent = GetObjectValue(Placed, TEXT("TestComponent"));
				const TArray<UObject*> Entries = GetEntries(PlacedComponent);
				const TArray<UObject*> PrefabEntries = GetEntries(GetComponent());
				if (!TestNotNull(TEXT("Placed component"), PlacedComponent) || !TestEqual(TEXT("Entry count"), Entries.Num(), 2) || !TestEqual(TEXT("Prefab entry count"), PrefabEntries.Num(), 2))
				{
					return;
				}
				for (int32 Index = 0; Index < Entries.Num(); ++Index)
				{
					const FString What = FString::Printf(TEXT("Entries[%d]"), Index);
					TestFalse(What + TEXT(" is not an archetype"), Entries[Index]->HasAnyFlags(RF_ArchetypeObject));
					TestTrue(What + TEXT(" is instanced into the placed instance"), Entries[Index]->IsIn(Placed));
					TestTrue(What + TEXT(" archetype resolves to the prefab's entry"), Entries[Index]->GetArchetype() == PrefabEntries[Index]);
				}

				const FPropertyEditorView View = MakePropertyEditorView(PlacedComponent);
				for (const TCHAR* Path : { TEXT("Entries[0].Value"), TEXT("Entries[1].Value") })
				{
					const TSharedPtr<IPropertyHandle> Handle = View.Find(Path);
					if (TestTrue(FString::Printf(TEXT("%s is exposed in the details panel"), Path), Handle.IsValid()))
					{
						TestFalse(FString::Printf(TEXT("%s is editable"), Path), Handle->IsEditConst());
					}
				}
			});

			It("Shows archetype-instanced entries of a placed Verse class instance as editable instances", [this]()
			{
				verse::entity* Placed = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld, verse::reference_value_test_entity::StaticClass()).SetEntityName(TEXT("PlacedVerseInstance")));
				if (!TestNotNull(TEXT("Placed instance"), Placed))
				{
					return;
				}
				UObject* PlacedComponent = GetObjectValue(Placed, TEXT("TestComponent"));
				const TArray<UObject*> Entries = GetEntries(PlacedComponent);
				const TArray<UObject*> TemplateEntries = GetTemplateEntries();
				if (!TestNotNull(TEXT("Placed component"), PlacedComponent) || !TestEqual(TEXT("Entry count"), Entries.Num(), 2) || !TestEqual(TEXT("Template entry count"), TemplateEntries.Num(), 2))
				{
					return;
				}
				for (int32 Index = 0; Index < Entries.Num(); ++Index)
				{
					const FString What = FString::Printf(TEXT("Entries[%d]"), Index);
					TestFalse(What + TEXT(" is not an archetype"), Entries[Index]->HasAnyFlags(RF_ArchetypeObject));
					TestTrue(What + TEXT(" is instanced into the placed instance"), Entries[Index]->IsIn(Placed));
					TestTrue(What + TEXT(" archetype resolves to its template"), Entries[Index]->GetArchetype() == TemplateEntries[Index]);
				}

				const FPropertyEditorView View = MakePropertyEditorView(PlacedComponent);
				for (const TCHAR* Path : { TEXT("Entries[0].Value"), TEXT("Entries[1].Value") })
				{
					const TSharedPtr<IPropertyHandle> Handle = View.Find(Path);
					if (TestTrue(FString::Printf(TEXT("%s is exposed in the details panel"), Path), Handle.IsValid()))
					{
						TestFalse(FString::Printf(TEXT("%s is editable"), Path), Handle->IsEditConst());
					}
				}
			});
		});

		// An object assigned to more than one field of the object that references it is an instance in each of them, as it would be if it were
		// outered to that object (which field owns it is not known from the values alone).
		Describe("Shared within one holder", [this]()
		{
			It("Shows an object referenced from multiple fields of one object as an instance in each", [this]()
			{
				UObject* Component = GetComponent();
				UObject* First = GetObjectValue(Component, TEXT("PairFirst"));
				if (!TestNotNull(TEXT("PairFirst"), First) || !TestTrue(TEXT("PairFirst and PairSecond hold the same entry"), First == GetObjectValue(Component, TEXT("PairSecond"))))
				{
					return;
				}

				const FPropertyEditorView View = MakePropertyEditorView(Component);
				TestTrue(TEXT("PairFirst is exposed in the details panel"), View.Find(TEXT("PairFirst")).IsValid());
				TestTrue(TEXT("PairSecond is exposed in the details panel"), View.Find(TEXT("PairSecond")).IsValid());
				TestTrue(TEXT("PairFirst is expanded inline as an instance"), View.Find(TEXT("PairFirst.Value")).IsValid());
				TestTrue(TEXT("PairSecond is expanded inline as an instance"), View.Find(TEXT("PairSecond.Value")).IsValid());
			});
		});

		// How objects in the prefab are classified relative to the object that references them (UE::GetReferenceValueType).
		Describe("Reference value types", [this]()
		{
			It("Classifies the component held by the prefab CDO as owned", [this]()
			{
				ExpectReferenceValueType(TEXT("Component relative to the prefab CDO"), GetPrefabCDO(), GetComponent(), UE::EReferenceValueType::Owned);
			});

			It("Classifies initializer-assigned entries as internal to the component", [this]()
			{
				const TArray<UObject*> Entries = GetEntries(GetComponent());
				if (TestEqual(TEXT("Entry count"), Entries.Num(), 2))
				{
					ExpectReferenceValueType(TEXT("Entries[0] relative to the component"), GetComponent(), Entries[0], UE::EReferenceValueType::Internal);
					ExpectReferenceValueType(TEXT("Entries[1] relative to the component"), GetComponent(), Entries[1], UE::EReferenceValueType::Internal);
				}
				ExpectReferenceValueType(TEXT("PairFirst relative to the component"), GetComponent(), GetObjectValue(GetComponent(), TEXT("PairFirst")), UE::EReferenceValueType::Internal);
			});

			It("Classifies an entry referenced from another holder as internal to both holders", [this]()
			{
				UObject* OtherHolder = ReferenceEntryFromNestedEntry();
				const TArray<UObject*> Entries = GetEntries(GetComponent());
				if (OtherHolder && Entries.Num() == 2)
				{
					ExpectReferenceValueType(TEXT("Entries[0] relative to the component"), GetComponent(), Entries[0], UE::EReferenceValueType::Internal);
					ExpectReferenceValueType(TEXT("Entries[0] relative to NestedEntries[0]"), OtherHolder, Entries[0], UE::EReferenceValueType::Internal);
				}
			});

			It("Classifies an entry extracted from a temporary as internal to the component", [this]()
			{
				UObject* Extracted = GetObjectValue(GetComponent(), TEXT("Extracted"));
				if (TestNotNull(TEXT("Extracted"), Extracted))
				{
					AddInfo(FString::Printf(TEXT("Extracted: %s (outer %s)"), *Extracted->GetPathName(), *GetNameSafe(Extracted->GetOuter())));
					ExpectReferenceValueType(TEXT("Extracted relative to the component"), GetComponent(), Extracted, UE::EReferenceValueType::Internal);
				}
			});

			It("Classifies a self-reference as internal", [this]()
			{
				ExpectReferenceValueType(TEXT("Component relative to itself"), GetComponent(), GetComponent(), UE::EReferenceValueType::Internal);
			});

			It("Classifies Verse class templates as external to the prefab", [this]()
			{
				const TArray<UObject*> TemplateEntries = GetTemplateEntries();
				if (TestEqual(TEXT("Template entry count"), TemplateEntries.Num(), 2))
				{
					ExpectReferenceValueType(TEXT("Template entry relative to the prefab component"), GetComponent(), TemplateEntries[0], UE::EReferenceValueType::External);
				}
			});

			It("Does not classify a back-reference to the prefab root as owned", [this]()
			{
				const UObject* PrefabCDO = GetPrefabCDO();
				const UObject* Component = GetComponent();
				if (TestNotNull(TEXT("Prefab CDO"), PrefabCDO) && TestNotNull(TEXT("Component"), Component))
				{
					const UE::EReferenceValueType Type = UE::GetReferenceValueType(Component, PrefabCDO);
					AddInfo(FString::Printf(TEXT("Prefab CDO relative to the component: %s"), ReferenceValueTypeToString(Type)));
					TestTrue(TEXT("Prefab CDO is not owned by the component"), Type != UE::EReferenceValueType::Owned);
				}
			});
		});

		Describe("Reference value types in the details panel", [this]()
		{
			It("Shows an entry referenced from another holder as an editable instance", [this]()
			{
				if (!ReferenceEntryFromNestedEntry())
				{
					return;
				}
				const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
				const TSharedPtr<IPropertyHandle> Handle = View.Find(TEXT("NestedEntries[0].Child.Value"));
				if (TestTrue(TEXT("NestedEntries[0].Child is expanded inline as an instance"), Handle.IsValid()))
				{
					TestFalse(TEXT("NestedEntries[0].Child.Value is editable"), Handle->IsEditConst());
				}
			});

			It("Shows an entry extracted from a temporary as an editable instance", [this]()
			{
				const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
				const TSharedPtr<IPropertyHandle> Handle = View.Find(TEXT("Extracted.Value"));
				if (TestTrue(TEXT("Extracted is expanded inline as an instance"), Handle.IsValid()))
				{
					TestFalse(TEXT("Extracted.Value is editable"), Handle->IsEditConst());
				}
			});

			It("Marks entity references as never edited inline", [this]()
			{
				const UClass* ComponentClass = verse::reference_value_test_component::StaticClass();
				const FArrayProperty* EntityReferences = CastField<FArrayProperty>(FindVerseProperty(ComponentClass, TEXT("EntityReferences")));
				const FArrayProperty* Entries = CastField<FArrayProperty>(FindVerseProperty(ComponentClass, TEXT("Entries")));
				if (!TestNotNull(TEXT("EntityReferences property"), EntityReferences) || !TestNotNull(TEXT("Entries property"), Entries))
				{
					return;
				}
				for (const FProperty* Property : { EntityReferences->Inner, Entries->Inner })
				{
					AddInfo(FString::Printf(TEXT("%s: EditInline=%s, NoEditInline=%s, SupportsDynamicInstance=%s"), *Property->GetOwnerProperty()->GetName(),
						Property->HasMetaData(TEXT("EditInline")) ? *Property->GetMetaData(TEXT("EditInline")) : TEXT("<none>"),
						Property->HasMetaData(TEXT("NoEditInline")) ? *Property->GetMetaData(TEXT("NoEditInline")) : TEXT("<none>"),
						Property->HasMetaData(TEXT("SupportsDynamicInstance")) ? *Property->GetMetaData(TEXT("SupportsDynamicInstance")) : TEXT("<none>")));
				}
				TestTrue(TEXT("EntityReferences elements are never edited inline"), EntityReferences->Inner->HasMetaData(TEXT("NoEditInline")));
				TestFalse(TEXT("Entries elements may be edited inline"), Entries->Inner->HasMetaData(TEXT("NoEditInline")));
			});
		});

		Describe("Reset to Default", [this]()
		{
			// Without the TEDS UI override every Verse-declared property that supports dynamic instancing is edited inline, so a reset instances the
			// default value regardless of how the current value relates to the holder.
			It("Instances the default value of an element when the TEDS UI override is disabled", [this]()
			{
				if (TedsUiOverrideCVar)
				{
					TedsUiOverrideCVar->Set(false, ECVF_SetByCode);
				}
				SetComponentEntryValue(1, EditedValue);

				const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
				const TSharedPtr<IPropertyHandle> Handle = View.Find(TEXT("Entries[1]"));
				if (!TestTrue(TEXT("Entries[1] is exposed in the details panel"), Handle.IsValid()))
				{
					return;
				}
				TestTrue(TEXT("Entries[1] differs from default after edit"), Handle->DiffersFromDefault());
				Handle->ResetToDefault();
				CompilePrefab();

				const TArray<UObject*> Entries = GetEntries(GetComponent());
				if (TestEqual(TEXT("Entry count after reset"), Entries.Num(), 2))
				{
					AddInfo(FString::Printf(TEXT("Entries[1] after reset: %s"), *GetPathNameSafe(Entries[1])));
					TestTrue(TEXT("Entries[1] is within the prefab after reset"), Entries[1] && Entries[1]->IsIn(GetPrefabCDO()));
					ExpectEntryValue(TEXT("Entries[1] after reset"), Entries[1], 3.0);
				}
			});

			// Matches the TEDS UI override disabled case above.
			It("Instances the default value of an element when the TEDS UI override is enabled", [this]()
			{
				SetComponentEntryValue(1, EditedValue);

				const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
				const TSharedPtr<IPropertyHandle> Handle = View.Find(TEXT("Entries[1]"));
				if (!TestTrue(TEXT("Entries[1] is exposed in the details panel"), Handle.IsValid()))
				{
					return;
				}
				Handle->ResetToDefault();
				CompilePrefab();

				const TArray<UObject*> Entries = GetEntries(GetComponent());
				const TArray<UObject*> TemplateEntries = GetTemplateEntries();
				if (TestEqual(TEXT("Entry count after reset"), Entries.Num(), 2) && TestEqual(TEXT("Template entry count"), TemplateEntries.Num(), 2))
				{
					AddInfo(FString::Printf(TEXT("Entries[1] after reset: %s"), *GetPathNameSafe(Entries[1])));
					TestTrue(TEXT("Entries[1] is not the template after reset"), Entries[1] != TemplateEntries[1]);
					TestTrue(TEXT("Entries[1] is within the prefab after reset"), Entries[1] && Entries[1]->IsIn(GetPrefabCDO()));
					ExpectEntryValue(TEXT("Entries[1] after reset"), Entries[1], 3.0);
					TestTrue(TEXT("Entries[1] is still editable inline after reset"), MakePropertyEditorView(GetComponent()).Find(TEXT("Entries[1].Value")).IsValid());
				}
			});
		});

		// Pasting an entry that is internal to the prefab is expected to copy it, with or without the TEDS UI override.
		Describe("Paste", [this]()
		{
			AfterEach([this]()
			{
				TestContext.Reset();
			});

			It("Pasting an entry over another entry in the same prefab copies it", [this]()
			{
				SetComponentEntryValue(0, EditedValue);
				const TArray<UObject*> EntriesBeforePaste = GetEntries(GetComponent());
				if (!TestEqual(TEXT("Entry count"), EntriesBeforePaste.Num(), 2))
				{
					return;
				}
				if (!PasteValue(GetComponent(), TEXT("Entries[1]"), CopyValue(GetComponent(), TEXT("Entries[0]"))))
				{
					return;
				}
				CompilePrefab();
				ExpectPastedCopy(1, GetPathNameSafe(EntriesBeforePaste[0]), EditedValue);
			});

			It("Pasting an entry from another prefab copies it", [this]()
			{
				const FString Name = TEXT("ReferenceValueSourcePrefab_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
				UEntityPrefab* SourcePrefab = UE::SceneGraphUtil::CreatePrefabOfType(TSubclassOf<verse::entity>(verse::reference_value_test_entity::StaticClass()), Name, FString(TEXT("/Game")) / Name);
				if (!TestNotNull(TEXT("Source prefab"), SourcePrefab))
				{
					return;
				}
				Assets.Add(SourcePrefab);
				UObject* SourceComponent = GetObjectValue(SourcePrefab->GeneratedClass->GetDefaultObject(), TEXT("TestComponent"));
				const TArray<UObject*> SourceEntries = GetEntries(SourceComponent);
				if (!TestNotNull(TEXT("Source prefab component"), SourceComponent) || !TestEqual(TEXT("Source entry count"), SourceEntries.Num(), 2))
				{
					return;
				}
				SetEntryValue(SourceEntries[0], EditedValue, SourceComponent, FindVerseProperty(SourceComponent->GetClass(), TEXT("Entries")), 0);

				if (!PasteValue(GetComponent(), TEXT("Entries[1]"), CopyValue(SourceComponent, TEXT("Entries[0]"))))
				{
					return;
				}
				CompilePrefab();
				ExpectPastedCopy(1, GetPathNameSafe(SourceEntries[0]), EditedValue);
			});

			// The import rejects a reference to an object that is private to another package (the level) before any instancing, so the target is unchanged.
			It("Pasting an entry from a placed instance is rejected", [this]()
			{
				TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
				verse::entity* Placed = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld, verse::reference_value_test_entity::StaticClass()).SetEntityName(TEXT("PasteSource")));
				UObject* PlacedComponent = Placed ? GetObjectValue(Placed, TEXT("TestComponent")) : nullptr;
				const TArray<UObject*> PlacedEntries = GetEntries(PlacedComponent);
				if (!TestNotNull(TEXT("Placed component"), PlacedComponent) || !TestEqual(TEXT("Placed entry count"), PlacedEntries.Num(), 2))
				{
					return;
				}
				SetEntryValue(PlacedEntries[0], EditedValue);

				const TArray<UObject*> EntriesBeforePaste = GetEntries(GetComponent());
				double ValueBeforePaste = 0.0;
				if (!TestEqual(TEXT("Entry count"), EntriesBeforePaste.Num(), 2) || !TestTrue(TEXT("Entries[1] has a value before paste"), TryGetEntryValue(EntriesBeforePaste[1], ValueBeforePaste)))
				{
					return;
				}
				const FString PathBeforePaste = GetPathNameSafe(EntriesBeforePaste[1]);

				AddExpectedMessage(TEXT("Illegal TEXT reference to a private object in external package"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
				PasteValue(GetComponent(), TEXT("Entries[1]"), CopyValue(PlacedComponent, TEXT("Entries[0]")));
				CompilePrefab();

				const TArray<UObject*> Entries = GetEntries(GetComponent());
				if (!TestEqual(TEXT("Entry count after paste"), Entries.Num(), 2))
				{
					return;
				}
				TestFalse(TEXT("Entries[1] does not reference the placed instance's entry"), Entries[1] && Entries[1]->IsIn(Placed));
				TestEqual(TEXT("Entries[1] is unchanged"), GetPathNameSafe(Entries[1]), PathBeforePaste);
				ExpectEntryValue(TEXT("Entries[1] after paste"), Entries[1], ValueBeforePaste);
			});
		});

		// References between entities within the same prefab also point at objects within the prefab's root, but those objects are not owned by
		// the component that references them, so the details panel and its edit operations are expected to keep them as references.
		Describe("References within the prefab", [this]()
		{
			BeforeEach([this]()
			{
				TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
				UWorld* World = TestContext->TestWorld;

				verse::entity* Root = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World, verse::reference_value_test_entity::StaticClass()).SetEntityName(TEXT("ReferenceRoot")));
				if (!TestTrue(TEXT("Root entity"), Root != nullptr))
				{
					return;
				}
				verse::entity* Referenced = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(TEXT("ReferencedEntity")).SetParentEntity(Root));
				if (!TestTrue(TEXT("Referenced entity"), Referenced != nullptr))
				{
					return;
				}
				UObject* RootComponent = GetObjectValue(Root, TEXT("TestComponent"));
				if (!TestTrue(TEXT("Set EntityReferences on the root's component"), SetObjectArray(RootComponent, TEXT("EntityReferences"), { Referenced })))
				{
					return;
				}

				// Only overridden values are carried over into the prefab.
				FProperty* ReferencesProperty = FindVerseProperty(RootComponent->GetClass(), TEXT("EntityReferences"));
				FEditPropertyChain Chain;
				Chain.AddTail(ReferencesProperty);
				Chain.SetActiveMemberPropertyNode(ReferencesProperty);
				UE::SendOverridePropertyEvent(RootComponent, FPropertyChangedEvent(ReferencesProperty, EPropertyChangeType::ValueSet), Chain);

				const FString Name = TEXT("EntityReferencePrefab_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
				UEntityPrefab* ReferencePrefab = UE::SceneGraphUtil::CreatePrefabOfType(TSubclassOf<verse::entity>(verse::reference_value_test_entity::StaticClass()), Name, FString(TEXT("/Game")) / Name);
				if (!TestNotNull(TEXT("Reference prefab"), ReferencePrefab))
				{
					return;
				}
				Assets.Add(ReferencePrefab);
				TestNotNull(TEXT("Prefab instance"), UE::SceneGraphUtil::CreatePrefabFromEntity(Root, ReferencePrefab));
				Prefab = ReferencePrefab;
			});

			AfterEach([this]()
			{
				TestContext.Reset();
			});

			It("Shows a reference to another entity in the prefab as a reference", [this]()
			{
				if (!GetReferencedEntity())
				{
					return;
				}

				const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
				TestTrue(TEXT("EntityReferences[0] is exposed in the details panel"), View.Find(TEXT("EntityReferences[0]")).IsValid());

				TArray<FString> InlinePaths;
				for (const TPair<FString, TSharedPtr<IPropertyHandle>>& Pair : View.Handles)
				{
					if (Pair.Key.StartsWith(TEXT("EntityReferences[0].")))
					{
						InlinePaths.Add(Pair.Key);
					}
				}
				if (!TestEqual(TEXT("EntityReferences[0] is not expanded inline as an instance"), InlinePaths.Num(), 0))
				{
					AddInfo(FString::Printf(TEXT("Expanded paths include %s"), *InlinePaths[0]));
				}
			});

			It("Pasting a reference copies the reference", [this]()
			{
				UObject* Referenced = GetReferencedEntity();
				if (!Referenced)
				{
					return;
				}
				const FString ReferencedPath = Referenced->GetPathName();

				FString CopiedValue;
				{
					const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
					const TSharedPtr<IPropertyHandle> Handle = View.Find(TEXT("EntityReferences[0]"));
					if (!TestTrue(TEXT("EntityReferences[0] handle"), Handle.IsValid()))
					{
						return;
					}
					Handle->GetValueAsFormattedString(CopiedValue);
					Handle->SetValueFromFormattedString(TEXT("None"));
				}

				{
					const FPropertyEditorView View = MakePropertyEditorView(GetComponent());
					const TSharedPtr<IPropertyHandle> Handle = View.Find(TEXT("EntityReferences[0]"));
					if (!TestTrue(TEXT("EntityReferences[0] handle after clearing it"), Handle.IsValid()))
					{
						return;
					}
					TestTrue(TEXT("Paste into EntityReferences[0] succeeded"), Handle->SetValueFromFormattedString(CopiedValue, EPropertyValueSetFlags::InstanceObjects) == FPropertyAccess::Success);
				}
				CompilePrefab();

				const TArray<UObject*> References = GetEntityReferences();
				if (TestEqual(TEXT("Entity reference count after paste"), References.Num(), 1))
				{
					const FString Path = References[0] ? References[0]->GetPathName() : FString(TEXT("<null>"));
					TestEqual(TEXT("EntityReferences[0] references the original entity"), Path, ReferencedPath);
				}
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
