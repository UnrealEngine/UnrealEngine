// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// BlueprintGraph-side implementation of the UnrealEd reload reinstancing bridge
// (IReloadReinstancingBridge), bound by a self-registering static when the BlueprintGraph
// module loads, so it is available before any code that can reach it runs.

#include "Kismet2/ReloadReinstancingBridge.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace UE::BlueprintGraph::Private
{
	/**
	 * Helper class used for re-instancing native and blueprint classes after hot-reload
	 */
	class FReloadClassReinstancer : public FBlueprintCompileReinstancer
	{

		/** Hot-reloaded version of the old class */
		UClass* NewClass;

		/** Necessary for delta serialization */
		TObjectPtr<UObject> CopyOfPreviousCDO;

		/**
		 * Sets the re-instancer up for new class re-instancing
		 *
		 * @param InNewClass Class that has changed after hot-reload
		 * @param InOldClass Class before it was hot-reloaded
		 */
		void SetupNewClassReinstancing(UClass* InNewClass, UClass* InOldClass);

		/**
		* Sets the re-instancer up for old class re-instancing. Always re-creates the CDO.
		*
		* @param InOldClass Class that has NOT changed after hot-reload
		*/
		void RecreateCDOAndSetupOldClassReinstancing(UClass* InOldClass);

	public:

		/** Sets the re-instancer up to re-instance native classes */
		FReloadClassReinstancer(UClass* InNewClass, UClass* InOldClass, UObject* InOldClassCDO,
			const TSet<UObject*>& InReinstancingObjects, TSet<UBlueprint*>& InCompiledBlueprints);

		/** Destructor */
		virtual ~FReloadClassReinstancer();

		// FSerializableObject interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		// End of FSerializableObject interface

		virtual bool IsClassObjectReplaced() const override { return true; }

		virtual void BlueprintWasRecompiled(UBlueprint* BP, bool bBytecodeOnly) override;

	protected:

		// FBlueprintCompileReinstancer interface
		virtual bool ShouldPreserveRootComponentOfReinstancedActor() const override { return false; }
		// End of FBlueprintCompileReinstancer interface

	private:
		/** Collection of blueprints already recompiled */
		TSet<UBlueprint*>& CompiledBlueprints;
	};

	FReloadClassReinstancer::FReloadClassReinstancer(UClass* InNewClass, UClass* InOldClass, UObject* InOldClassCDO, const TSet<UObject*>& InReinstancingObjects, TSet<UBlueprint*>& InCompiledBlueprints)
		: NewClass(nullptr)
		, CopyOfPreviousCDO(nullptr)
		, CompiledBlueprints(InCompiledBlueprints)
	{
		ensure(InOldClass);
		ensure(!HotReloadedOldClass && !HotReloadedNewClass);
		HotReloadedOldClass = InOldClass;
		HotReloadedNewClass = InNewClass ? InNewClass : InOldClass;
		OriginalCDO = InOldClassCDO;

		for (UObject* Object : InReinstancingObjects)
		{
			ObjectsThatShouldUseOldStuff.Add(Object);
		}

		// If InNewClass is NULL, then the old class has not changed after hot-reload.
		// However, we still need to check for changes to its constructor code (CDO values).
		if (InNewClass)
		{
			SetupNewClassReinstancing(InNewClass, InOldClass);

			TMap<UObject*, UObject*> ClassRedirects;
			ClassRedirects.Add(InOldClass, InNewClass);

			for (TObjectIterator<UBlueprint> BlueprintIt; BlueprintIt; ++BlueprintIt)
			{
				constexpr EArchiveReplaceObjectFlags ReplaceObjectArchFlags = (EArchiveReplaceObjectFlags::IgnoreOuterRef | EArchiveReplaceObjectFlags::IgnoreArchetypeRef);
				FArchiveReplaceObjectRef<UObject> ReplaceObjectArch(*BlueprintIt, ClassRedirects, ReplaceObjectArchFlags);
			}
		}
		else
		{
			RecreateCDOAndSetupOldClassReinstancing(InOldClass);
		}
	}

	FReloadClassReinstancer::~FReloadClassReinstancer()
	{
		// Make sure the base class does not remove the DuplicatedClass from root, we not always want it.
		// For example when we're just reconstructing CDOs. Other cases are handled by HotReloadClassReinstancer.
		DuplicatedClass = nullptr;

		ensure(HotReloadedOldClass);
		HotReloadedOldClass = nullptr;
		HotReloadedNewClass = nullptr;
	}

	void FReloadClassReinstancer::SetupNewClassReinstancing(UClass* InNewClass, UClass* InOldClass)
	{
		// Set base class members to valid values
		ClassToReinstance = InNewClass;
		DuplicatedClass = InOldClass;
		bHasReinstanced = false;
		NewClass = InNewClass;

		SaveClassFieldMapping(InOldClass);

		ObjectsThatShouldUseOldStuff.Add(InOldClass); //CDO of REINST_ class can be used as archetype

		TArray<UClass*> ChildrenOfClass;
		GetDerivedClasses(InOldClass, ChildrenOfClass);
		for (auto ClassIt = ChildrenOfClass.CreateConstIterator(); ClassIt; ++ClassIt)
		{
			UClass* ChildClass = *ClassIt;
			UBlueprint* ChildBP = Cast<UBlueprint>(ChildClass->ClassGeneratedBy);
			if (ChildBP && !ChildBP->HasAnyFlags(RF_BeingRegenerated))
			{
				// If this is a direct child, change the parent and relink so the property chain is valid for reinstancing
				if (!ChildBP->HasAnyFlags(RF_NeedLoad))
				{
					if (ChildClass->GetSuperClass() == InOldClass)
					{
						ReparentChild(ChildBP);
					}

					Children.AddUnique(ChildBP);
					if (ChildBP->ParentClass == InOldClass)
					{
						ChildBP->ParentClass = NewClass;
					}
				}
				else
				{
					// If this is a child that caused the load of their parent, relink to the REINST class so that we can still serialize in the CDO, but do not add to later processing
					ReparentChild(ChildClass);
				}
			}
		}

		// Finally, remove the old class from Root so that it can get GC'd and mark it as CLASS_NewerVersionExists
		InOldClass->RemoveFromRoot();
		InOldClass->ClassFlags |= CLASS_NewerVersionExists;
	}

	void FReloadClassReinstancer::RecreateCDOAndSetupOldClassReinstancing(UClass* InOldClass)
	{
		// Set base class members to valid values
		ClassToReinstance = InOldClass;
		DuplicatedClass = InOldClass;
		bHasReinstanced = false;
		NewClass = InOldClass; // The class doesn't change in this case

		SaveClassFieldMapping(InOldClass);

		TArray<UClass*> ChildrenOfClass;
		GetDerivedClasses(InOldClass, ChildrenOfClass);
		for (auto ClassIt = ChildrenOfClass.CreateConstIterator(); ClassIt; ++ClassIt)
		{
			UClass* ChildClass = *ClassIt;
			UBlueprint* ChildBP = Cast<UBlueprint>(ChildClass->ClassGeneratedBy);
			if (ChildBP && !ChildBP->HasAnyFlags(RF_BeingRegenerated))
			{
				if (!ChildBP->HasAnyFlags(RF_NeedLoad))
				{
					Children.AddUnique(ChildBP);
					UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(ChildBP->GeneratedClass);
					UObject* CurrentCDO = BPGC ? BPGC->GetDefaultObject(false) : nullptr;
					if (CurrentCDO && (OriginalCDO == CurrentCDO->GetArchetype()))
					{
						BPGC->OverridenArchetypeForCDO = OriginalCDO;
					}
				}
			}
		}
	}

	void FReloadClassReinstancer::AddReferencedObjects(FReferenceCollector& Collector)
	{
		FBlueprintCompileReinstancer::AddReferencedObjects(Collector);
		Collector.AllowEliminatingReferences(false);
		Collector.AddReferencedObject(CopyOfPreviousCDO);
		Collector.AllowEliminatingReferences(true);
	}

	void FReloadClassReinstancer::BlueprintWasRecompiled(UBlueprint* BP, bool bBytecodeOnly)
	{
		CompiledBlueprints.Add(BP);

		FBlueprintCompileReinstancer::BlueprintWasRecompiled(BP, bBytecodeOnly);
	}

	class FReloadReinstancingBridgeImpl final : public IReloadReinstancingBridge
	{
	public:
		virtual void ReinstanceClassAfterReload(UClass* NewClass, UClass* OldClass, UObject* OldClassCDO, const TSet<UObject*>& ReinstancingObjects, TSet<UBlueprint*>& CompiledBlueprints) override
		{
			TSharedPtr<FReloadClassReinstancer> ReinstanceHelper = MakeShareable(new FReloadClassReinstancer(
				NewClass, OldClass, OldClassCDO, ReinstancingObjects, CompiledBlueprints));
			ReinstanceHelper->ReinstanceObjects(true);
		}

		virtual void UpdateScriptStructsInNodes(const TMap<UScriptStruct*, UScriptStruct*>& ChangedStructs, TFunction<void(UBlueprint*, UK2Node*)> OnNodeFoundOrUpdated) override
		{
			FBlueprintEditorUtils::UpdateScriptStructsInNodes(ChangedStructs, MoveTemp(OnNodeFoundOrUpdated));
		}

		virtual void UpdateEnumsInNodes(const TMap<UEnum*, UEnum*>& ChangedEnums, TFunction<void(UBlueprint*, UK2Node*)> OnNodeFoundOrUpdated) override
		{
			FBlueprintEditorUtils::UpdateEnumsInNodes(ChangedEnums, MoveTemp(OnNodeFoundOrUpdated));
		}

		virtual void CompileBlueprint(UBlueprint* Blueprint, EBlueprintCompileOptions Options) override
		{
			FKismetEditorUtilities::CompileBlueprint(Blueprint, Options);
		}
	};

	static FReloadReinstancingBridgeImpl GReloadReinstancingBridgeImpl;
	static struct FReloadReinstancingBridgeRegistrar
	{
		FReloadReinstancingBridgeRegistrar() { SetReloadReinstancingBridge(&GReloadReinstancingBridgeImpl); }
		~FReloadReinstancingBridgeRegistrar() { SetReloadReinstancingBridge(nullptr); }
	} GReloadReinstancingBridgeRegistrar_Instance;

} // namespace UE::BlueprintGraph::Private
