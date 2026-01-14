// Copyright Epic Games, Inc. All Rights Reserved.

#include "StructUtils/StructReinstancer.h"

#if WITH_EDITOR
#include "Logging/StructuredLog.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/UObjectIterator.h"

namespace UE::StructUtils::Private
{
	static thread_local FStructReinstancer* CurrentReinstancer = nullptr;
}

namespace UE::StructUtils
{

FStructReinstancer* FStructReinstancer::GetInstance()
{
	return Private::CurrentReinstancer;
}

void FStructReinstancer::AddStruct(TNotNull<const UScriptStruct*> Original, TNotNull<const UScriptStruct*> Duplicated)
{
	StructuresToReinstantiate.Emplace(Original, Duplicated, nullptr);
}

void FStructReinstancer::SetCompiledStruct(TNotNull<const UScriptStruct*> Original, TNotNull<const UScriptStruct*> NewStruct)
{
	FStruct* Found = StructuresToReinstantiate.FindByPredicate(
		[Original](const FStruct& Other)
		{
			return Other.Original == Original;
		});
	if (ensure(Found))
	{
		Found->New = NewStruct;
	}
}

void FStructReinstancer::CollectObjects()
{
	if (StructuresToReinstantiate.Num() == 0)
	{
		return;
	}

	// Call AddStructReferencedObjects on all object to find the InstancedStruct/PropertyBag/... that uses the struct.

	// Helper preference collector, does not collect anything, but makes sure AddStructReferencedObjects() gets called e.g. on instanced struct. 
	class FVisitorReferenceCollector : public FReferenceCollector
	{
	public:
		virtual bool IsIgnoringArchetypeRef() const override
		{
			return false;
		}
		virtual bool IsIgnoringTransient() const override
		{
			return false;
		}
		virtual void HandleObjectReference(UObject*& Object, const UObject* ReferencingObject, const FProperty* ReferencingProperty) override
		{
			// Empty
		}
	};
	struct FDataForReinstanciation
	{
		TNotNull<UObject*> Object;
		UObject* ClassGeneratedBy = nullptr;
		TNotNull<UStruct*> Struct;
		TNotNull<void*> Data;
		const UStruct* SuperStruct = nullptr;
		const void* SuperData = nullptr;
	};

	FVisitorReferenceCollector Collector;

	// bRequiresReinstanciation will be set (in AddStructReferencedObjects) when the struct is reached.
	check(bSerializingForReinstanciation == false);
	bRequiresReinstanciation = false;

	TArray<FDataForReinstanciation> ReinstanciationDatas;

	// Handle regular UObjects
	for (TObjectIterator<UObject> ObjectIt; ObjectIt; ++ObjectIt)
	{
		UObject* Object = *ObjectIt;

		Object->CallAddReferencedObjects(Collector);
		Collector.AddPropertyReferencesWithStructARO(Object->GetClass(), Object);

		if (bRequiresReinstanciation)
		{
			ReinstanciationDatas.Emplace(Object, Object->GetClass()->ClassGeneratedBy.Get(), Object->GetClass(), (void*)Object, Object->GetClass(), (const void*)Object->GetClass()->GetDefaultObject());
			bRequiresReinstanciation = false;
		}
	}

	// Handle CDOs and sparse class data 
	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		UClass* Class = *ClassIt;

		// Handle Sparse class data
		if (void* SparseData = const_cast<void*>(Class->GetSparseClassData(EGetSparseClassDataMethod::ReturnIfNull)))
		{
			UScriptStruct* SparseDataStruct = Class->GetSparseClassDataStruct();
			Collector.AddPropertyReferencesWithStructARO(SparseDataStruct, SparseData);

			if (bRequiresReinstanciation)
			{
				UClass* SuperClass = Class->GetSuperClass();
				const UScriptStruct* SuperSCDType = SuperClass ? SuperClass->GetSparseClassDataStruct() : nullptr;
				const void* SuperSCD = SuperClass ? SuperClass->GetSparseClassData(EGetSparseClassDataMethod::ReturnIfNull) : nullptr;
				ReinstanciationDatas.Emplace(Class, Class->ClassGeneratedBy.Get(), SparseDataStruct, SparseData, SuperSCDType, (const void*)SuperSCD);
				bRequiresReinstanciation = false;
			}
		}

		// Handle CDO
		if (UObject* CDO = Class->GetDefaultObject())
		{
			Collector.AddPropertyReferencesWithStructARO(Class, CDO);

			if (bRequiresReinstanciation)
			{
				const UClass* SuperClass = Class->GetSuperClass();
				const void* SuperData = SuperClass ? SuperClass->GetDefaultObject() : nullptr;
				ReinstanciationDatas.Emplace(CDO, Class->ClassGeneratedBy.Get(), Class, (void*)CDO, SuperClass, (const void*)SuperData);
				bRequiresReinstanciation = false;
			}
		}
	}

	ensure(bRequiresReinstanciation == false);

	ObjectsToReinstanciate.Reset();
	ObjectsToReinstanciate.Reserve(ReinstanciationDatas.Num());
	for (FDataForReinstanciation& ReinstanciationData : ReinstanciationDatas)
	{
		bSerializingForReinstanciation = true;

		UE_LOGFMT(LogClass, Verbose, "Serialize object {Name}", ReinstanciationData.Object->GetFullName());

		TArray<uint8> Buffer;
		FObjectWriter Writer(Buffer);
		ReinstanciationData.Struct->SerializeTaggedProperties(
			Writer,
			(uint8*)((void*)ReinstanciationData.Data),
			ReinstanciationData.SuperStruct,
			(uint8*)ReinstanciationData.SuperData,
			ReinstanciationData.Object
		);

		bSerializingForReinstanciation = false;

		ObjectsToReinstanciate.Emplace(
			FObjectKey(ReinstanciationData.Object),
			FObjectKey(ReinstanciationData.ClassGeneratedBy),
			TObjectKey<UStruct>(ReinstanciationData.Struct),
			ReinstanciationData.Data,
			TObjectKey<const UStruct>(ReinstanciationData.SuperStruct),
			ReinstanciationData.SuperData,
			MoveTemp(Buffer)
		);
	}
}

void FStructReinstancer::ReinstanceObjects()
{
	// We want archetype to be re-instantiated before a child in case the child uses the archetype in the serializer.
	struct FSortedSavedData
	{
		UObject* Object;
		UObject* Archetype;
		int32 SavedDataIndex;
	};

	TArray<FSortedSavedData> SortedDatas;
	SortedDatas.Reserve(ObjectsToReinstanciate.Num());
	for (int32 Index = 0; Index < ObjectsToReinstanciate.Num(); ++Index)
	{
		if (UObject* SavedObject = ObjectsToReinstanciate[Index].Object.ResolveObjectPtr())
		{
			SortedDatas.Emplace(SavedObject, SavedObject->GetArchetype(), Index);
		}
	}

	SortedDatas.Sort([](const FSortedSavedData& A, const FSortedSavedData& B)
		{
			return A.Archetype == nullptr || A.Object == B.Archetype;
		});
	for (FSortedSavedData& SortedData : SortedDatas)
	{
		const FSavedDataForReinstanciation& SavedData = ObjectsToReinstanciate[SortedData.SavedDataIndex];
		UObject* SavedObject = SortedData.Object;
		UStruct* SavedStruct = SavedData.Struct.ResolveObjectPtr();
		if (ensure(SavedStruct))
		{
			if (const UClass* Class = Cast<const UClass>(SavedStruct); Class && Class->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				continue;
			}
			if (const UScriptStruct* Struct = Cast<const UScriptStruct>(SavedStruct); Struct && (Struct->StructFlags & STRUCT_NewerVersionExists) != 0)
			{
				continue;
			}

			const UStruct* SavedSuperStruct = SavedData.SuperStruct.ResolveObjectPtr();
			const void* SavedSuperObjectData = SavedSuperStruct ? SavedData.SuperObjectData : nullptr;

			bSerializingForReinstanciation = true;

			UE_LOGFMT(LogClass, Verbose, "Reinstance object {Name}", SavedObject->GetFullName());

			FObjectReader Reader(SavedData.Buffer);
			SavedStruct->SerializeTaggedProperties(
				Reader,
				(uint8*)(void*)SavedData.ObjectData,
				SavedSuperStruct,
				(const uint8*)SavedSuperObjectData);

			bSerializingForReinstanciation = false;
		}
	}
}

FStructReinstancerScope::FStructReinstancerScope()
{
	OldStructReinstancer = Private::CurrentReinstancer;
	Private::CurrentReinstancer = new FStructReinstancer();
}

FStructReinstancerScope::~FStructReinstancerScope()
{
	delete Private::CurrentReinstancer;
	Private::CurrentReinstancer = OldStructReinstancer;
}

}
#endif // WITH_EDITOR
