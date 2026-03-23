// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/PCGMetadataAttributeGeneric.h"

#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "Serialization/ArchiveCountMem.h"
#include "UObject/TextProperty.h"

namespace PCG::Private
{
	class FNullArchive : public FArchive
	{
		//override FObjectPtr to do nothing
		virtual FArchive& operator<<(struct FObjectPtr& Value) override
		{
			return *this;
		}
	};

	/**
	 * Equivalent of the method in PropertyBag to convert the descriptor to a property.
	 *
	 */
	FProperty* CreatePropertyFromDesc(const FPCGMetadataAttributeDesc& Desc, const FFieldVariant PropertyScope)
	{
		// Handle array and nested containers properties
		if (Desc.ContainerTypes.Num() > 0)
		{
			FProperty* Prop = nullptr; // the first created container will fill the return value, nested ones will fill the inner

			// support for nested containers, i.e. : TArray<TArray<float>>
			FFieldVariant PropertyOwner = PropertyScope;
			FProperty** ValuePropertyPtr = &Prop;

			// Create the container list
			for (EPCGMetadataAttributeContainerTypes BagContainerType : Desc.ContainerTypes)
			{
				switch(BagContainerType)
				{
				case EPCGMetadataAttributeContainerTypes::Array:
					{
						// create an array property as a container for the tail
						FArrayProperty* ArrayProperty = new FArrayProperty(PropertyOwner, Desc.Name);
						*ValuePropertyPtr = ArrayProperty;
						ValuePropertyPtr = &ArrayProperty->Inner;
						PropertyOwner = ArrayProperty;
						break;
					}
				case EPCGMetadataAttributeContainerTypes::Set:
					{
						// create a set property as a container for the tail
						FSetProperty* SetProperty = new FSetProperty(PropertyOwner, Desc.Name);
						*ValuePropertyPtr = SetProperty;
						ValuePropertyPtr = &SetProperty->ElementProp;
						PropertyOwner = SetProperty;
						break;
					}
				case EPCGMetadataAttributeContainerTypes::Map:
					{
						// create a map property as a container for the tail
						FMapProperty* MapProperty = new FMapProperty(PropertyOwner, Desc.Name);
						*ValuePropertyPtr = MapProperty;
						ValuePropertyPtr = &MapProperty->ValueProp;
						PropertyOwner = MapProperty;

						// create the key property (container types are not supported for keys)
						FPCGMetadataAttributeDesc KeyDesc;
						KeyDesc.ValueType = Desc.KeyType;
						KeyDesc.ValueTypeObject = Desc.KeyTypeObject;
						KeyDesc.Name = Desc.Name;
						FProperty* KeyProp = CreatePropertyFromDesc(KeyDesc, PropertyOwner);
						if (!KeyProp)
						{
							delete MapProperty;
							return nullptr;
						}

						MapProperty->KeyProp = KeyProp;
						break;
					}
				default:
					ensureMsgf(false, TEXT("Unsupported container type %s"), *UEnum::GetValueAsString(BagContainerType));
					break;
				}
			}

			// finally create the tail type
			FPCGMetadataAttributeDesc InnerDesc = Desc;
			InnerDesc.ContainerTypes.Reset();
			*ValuePropertyPtr = CreatePropertyFromDesc(InnerDesc, PropertyOwner);

			if (*ValuePropertyPtr == nullptr)
			{
				delete Prop;
				return nullptr;
			}
			else
			{
				return Prop;
			}
		}

		const UScriptStruct* ScriptStruct = nullptr;

		switch (Desc.ValueType)
		{
		case EPCGMetadataTypes::Boolean:
			{
				FBoolProperty* Prop = new FBoolProperty(PropertyScope, Desc.Name);
				Prop->SetBoolSize(sizeof(bool), true); // Enable native access (init the whole byte, rather than just first bit)
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::Byte:
			{
				FByteProperty* Prop = new FByteProperty(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::Integer32:
			{
				FIntProperty* Prop = new FIntProperty(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::Integer64:
			{
				FInt64Property* Prop = new FInt64Property(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::Float:
			{
				FFloatProperty* Prop = new FFloatProperty(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::Double:
			{
				FDoubleProperty* Prop = new FDoubleProperty(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::Name:
			{
				FNameProperty* Prop = new FNameProperty(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::String:
			{
				FStrProperty* Prop = new FStrProperty(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				return Prop;
			}
		case EPCGMetadataTypes::Text:
			{
				FTextProperty* Prop = new FTextProperty(PropertyScope, Desc.Name);
				return Prop;
			}
		case EPCGMetadataTypes::Enum:
			if (const UEnum* Enum = Cast<UEnum>(Desc.ValueTypeObject))
			{
				FEnumProperty* Prop = new FEnumProperty(PropertyScope, Desc.Name);
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
				FNumericProperty* UnderlyingProp = new FByteProperty(Prop, "UnderlyingType"); // HACK: Hardwire to byte property for now for BP compatibility
				UnderlyingProp->SetPropertyFlags(CPF_HasGetValueTypeHash | CPF_IsPlainOldData);
				Prop->SetEnum(const_cast<UEnum*>(Enum));
				Prop->AddCppProperty(UnderlyingProp);
				return Prop;
			}
			break;
		case EPCGMetadataTypes::SoftObjectPath:
			ScriptStruct = TBaseStructure<FSoftObjectPath>::Get();
			break;
		case EPCGMetadataTypes::SoftClassPath:
			ScriptStruct = TBaseStructure<FSoftClassPath>::Get();
			break;
		case EPCGMetadataTypes::Vector2:
			ScriptStruct = TBaseStructure<FVector2D>::Get();
			break;
		case EPCGMetadataTypes::Vector:
			ScriptStruct = TBaseStructure<FVector>::Get();
			break;
		case EPCGMetadataTypes::Vector4:
			ScriptStruct = TBaseStructure<FVector4>::Get();
			break;
		case EPCGMetadataTypes::Quaternion:
			ScriptStruct = TBaseStructure<FQuat>::Get();
			break;
		case EPCGMetadataTypes::Rotator:
			ScriptStruct = TBaseStructure<FRotator>::Get();
			break;
		case EPCGMetadataTypes::Transform:
			ScriptStruct = TBaseStructure<FTransform>::Get();
			break;
		case EPCGMetadataTypes::Struct:
			ScriptStruct = Cast<UScriptStruct>(Desc.ValueTypeObject);
			break;

		// @todo_pcg: Support class and objects
// 		case EPCGMetadataTypes::Class:
// 			if (const UClass* Class = Cast<UClass>(Desc.ValueTypeObject))
// 			{
// 				FClassProperty* Prop = new FClassProperty(PropertyScope, Desc.Name);
// #if WITH_EDITORONLY_DATA
// 				Prop->SetMetaClass(const_cast<UClass*>(Desc.ValueTypeObject ? Cast<UClass>(Desc.ValueTypeObject) : Class));
// #else
// 				Prop->SetMetaClass(const_cast<UClass*>(Class));
// #endif
// 				Prop->PropertyClass = UClass::StaticClass();
// 				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
// 				return Prop;
// 			}
// 			break;
// 		case EPCGMetadataTypes::SoftClass:
// 			if (const UClass* Class = Cast<UClass>(Desc.ValueTypeObject))
// 			{
// 				FSoftClassProperty* Prop = new FSoftClassProperty(PropertyScope, Desc.Name);
// #if WITH_EDITORONLY_DATA
// 				Prop->SetMetaClass(const_cast<UClass*>(Desc.ValueTypeObject ? Cast<UClass>(Desc.ValueTypeObject) : Class));
// #else
// 				Prop->SetMetaClass(const_cast<UClass*>(Class));
// #endif
// 				Prop->PropertyClass = UClass::StaticClass();
// 				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
// 				return Prop;
// 			}
// 			break;
// 		case EPCGMetadataTypes::Object:
// 			if (const UClass* Class = Cast<UClass>(Desc.ValueTypeObject))
// 			{
// 				FObjectProperty* Prop = new FObjectProperty(PropertyScope, Desc.Name);
// 				if (Class->HasAnyClassFlags(CLASS_DefaultToInstanced))
// 				{
// 					Prop->SetPropertyFlags(CPF_InstancedReference);
// 				}
// 				Prop->SetPropertyClass(const_cast<UClass*>(Class));
// 				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash | CPF_TObjectPtr);
// 				return Prop;
// 			}
// 			break;
// 		case EPCGMetadataTypes::SoftObject:
// 			if (const UClass* Class = Cast<UClass>(Desc.ValueTypeObject))
// 			{
// 				FSoftObjectProperty* Prop = new FSoftObjectProperty(PropertyScope, Desc.Name);
// 				if (Class->HasAnyClassFlags(CLASS_DefaultToInstanced))
// 				{
// 					Prop->SetPropertyFlags(CPF_InstancedReference);
// 				}
// 				Prop->SetPropertyClass(const_cast<UClass*>(Class));
// 				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
// 				return Prop;
// 			}
// 			break;
		default:
			ensureMsgf(false, TEXT("Unhandled type %s"), *UEnum::GetValueAsString(Desc.ValueType));
		}

		if (ScriptStruct)
		{
			FStructProperty* Prop = new FStructProperty(PropertyScope, Desc.Name);
			Prop->Struct = const_cast<UScriptStruct*>(ScriptStruct);

			if (ScriptStruct->GetCppStructOps() && ScriptStruct->GetCppStructOps()->HasGetTypeHash())
			{
				Prop->SetPropertyFlags(CPF_HasGetValueTypeHash);
			}

			if (ScriptStruct->StructFlags & STRUCT_HasInstancedReference)
			{
				Prop->SetPropertyFlags(CPF_ContainsInstancedReference);
			}

			return Prop;
		}

		return nullptr;
	}

	/**
	 * Taken from FArrayProperty::CopyValuesInternal in order to leverage MemCpy when we have plain old data
	 * with the optimization twist for Object copies (also present in CopyValuesInternal)
	 * @todo_pcg: Refactorize it in Core to re-use it. Maybe add it to FScriptArrayHelper?
	 */
	void CopyArray(const FArrayProperty* InProperty, void* DestPtr, const void* SrcPtr, int32 Count)
	{
		const FProperty* Inner = InProperty ? InProperty->Inner : nullptr;

		if (!Inner || Count <= 0 || !DestPtr || !SrcPtr)
		{
			return;
		}

		size_t Size = Inner->GetElementSize();
		const uint8* SrcData = (uint8*)SrcPtr;
		uint8* DestData = (uint8*)DestPtr;
		if (!(Inner->PropertyFlags & CPF_IsPlainOldData))
		{
			// If we are in the closed body of a transaction, we have a special case for `FObjectProperty` that vastly
			// improves performance when copying arrays around (in the order of 4x faster). We **do not want** to do
			// this optimization with anything that derives from `FObjectProperty` though, so we **do not use** `IsA`
			// as that would all catch classes that inherited from `FObjectProperty`!
			if (AutoRTFM::IsClosed() && (Inner->GetClass() == FObjectProperty::StaticClass()))
			{
				#if UE_WITH_REMOTE_OBJECT_HANDLE
				// CopyCompleteValue will resolve handles in the RawPtr <- TObjectPtr case.
				// Since we can't abort while in an open scope, use a speculation scope to defer any
				// migrations until this scope ends.
				UE::RemoteExecutor::FSpeculationExecutionScope AvoidMigrationsInTheOpen;
				#endif

				// Since we've already written to each location that we are going to be copying over below, we know that
				// all of the record-writes that the transactional system would have inserted are no-ops. Also, each copy
				// of a `TObjectPtr` will go into the open to do mark the object as reachable, so by doing a single open
				// here we can avoid doing N calls to record-write and N calls to open for each object in the array. Big
				// saving on large arrays!
				UE_AUTORTFM_OPEN_NO_VALIDATION
				{
					// This optimization assumes that `FObjectProperty` is just backed by a `TObjectPtr` which when copying
					// does not do any heap allocations, just pulls over the pointer to the underlying `UObject` and then
					// marks it as reachable for incremental reachability analysis. Lets check that this is still the case
					// here so that if anyone ever changes that in future this line will shout at them!
					static_assert(std::is_same_v<decltype(FObjectProperty::GetDefaultPropertyValue()), TObjectPtr<UObject>>);

					for (int32 i = 0; i < Count; i++)
					{
						Inner->CopyCompleteValue(DestData + i * Size, SrcData + i * Size);
					}
				};
			}
			else
			{
				for (int32 i = 0; i < Count; i++)
				{
					Inner->CopyCompleteValue(DestData + i * Size, SrcData + i * Size);
				}
			}
		}
		else
		{
			FMemory::Memcpy(DestData, SrcData, Count * Size);
		}
	}
}

/**
 * Create a new wrapper using the Attribute desc. This is expected to be stored in a SharedPtr to avoid having
 * to always recreate it.
 */
FPCGAttributeProperty::FPCGAttributeProperty(const FPCGMetadataAttributeDesc& InAttributeDesc)
{
	// Use an array property to be able to leverage FScriptArrayHelper. It will contain the property
	// that matches with the Descriptor.
	// Note: CreatePropertyFromDesc will allocate a raw pointer, and Property will become its owner. When Property
	// is destroyed, all allocated properties will also be deleted. It's all done internally.
	Property = MakeUnique<FArrayProperty>(FFieldVariant{nullptr}, NAME_None);
	FProperty* NewProperty = PCG::Private::CreatePropertyFromDesc(InAttributeDesc, Property.Get());

	if (!NewProperty)
	{
		// ERROR
		Property.Reset();
		return;
	}

	Property->AddCppProperty(NewProperty);
	// We need to link the property so it fills the Property Flags and other members correctly.
	// We don't need an archive (that's how it is done in the FProperty::StaticLink), but FNullArchive is private so we copied it.
	PCG::Private::FNullArchive ArDummy;
	Property->Link(ArDummy);

	// Cache info if the data is plain old data.
	bIsPlainOldData = !!(NewProperty->PropertyFlags & CPF_IsPlainOldData);

	// Compress strings and soft paths, if they are not in a container.
	bCompressData = InAttributeDesc.ContainerTypes.IsEmpty() &&
		(InAttributeDesc.ValueType == EPCGMetadataTypes::String
		|| InAttributeDesc.ValueType == EPCGMetadataTypes::Text
		|| InAttributeDesc.ValueType == EPCGMetadataTypes::SoftObjectPath
		|| InAttributeDesc.ValueType == EPCGMetadataTypes::SoftClassPath
		|| InAttributeDesc.ValueTypeObject == TBaseStructure<FSoftObjectPath>().Get()
		|| InAttributeDesc.ValueTypeObject == TBaseStructure<FSoftClassPath>().Get());

	InnerElementCachedSize = NewProperty->GetElementSize();
}

FPCGAttributeProperty::~FPCGAttributeProperty() = default;

void FPCGAttributeProperty::Copy(void* DestPtr, const void* SrcPtr, int32 Count)
{
	PCG::Private::CopyArray(Property.Get(), DestPtr, SrcPtr, Count);
}

bool FPCGAttributeProperty::IsValid() const
{
	return Property.IsValid() && Property->Inner != nullptr;
}

const void* FPCGAttributeProperty::GetPtrInArray(const void* InArrayStart, int32 Index) const
{
	check(InnerElementCachedSize > 0);
	return static_cast<const uint8*>(InArrayStart) + Index * InnerElementCachedSize;
}

FPCGAttributeDefaultValue::~FPCGAttributeDefaultValue()
{
	Destroy();
}

void FPCGAttributeDefaultValue::Init(TSharedPtr<FPCGAttributeProperty> InUnderlyingProperty)
{
	if (!InUnderlyingProperty || !InUnderlyingProperty->IsValid())
	{
		return;
	}

	// Check if we already have a property set. If the property is the same type, we can keep the allocated memory.
	// Otherwise we have to destroy it.
	if (UnderlyingProperty && UnderlyingProperty->IsValid() && Memory)
	{
		if (UnderlyingProperty->Property->SameType(InUnderlyingProperty->Property.Get()))
		{
			UnderlyingProperty = MoveTemp(InUnderlyingProperty);
			return;
		}
	}

	Destroy();

	UnderlyingProperty = MoveTemp(InUnderlyingProperty);
	Memory = UnderlyingProperty->Property->Inner->AllocateAndInitializeValue();
}

void FPCGAttributeDefaultValue::CopyFrom(const void* SrcData)
{
	check(Memory);
	UnderlyingProperty->Copy(GetRawPtr(), SrcData, /*Count=*/1);
}

void FPCGAttributeDefaultValue::Destroy()
{
	if (Memory)
	{
		if (ensureMsgf(UnderlyingProperty && UnderlyingProperty->IsValid(),
			TEXT("Memory is allocated but we do not have an underlying property. This is ill-formed and will leak memory")))
		{
			UnderlyingProperty->Property->Inner->DestroyValue(Memory);
		}

		FMemory::Free(Memory);
	}

	Memory = nullptr;
}

FPCGMetadataAttributeGeneric::FPCGMetadataAttributeGeneric(const FPCGMetadataAttributeDesc& InAttributeDesc, FPCGMetadataDomain* InMetadata, bool bInAllowsInterpolation)
	: FPCGMetadataAttributeBase(InMetadata, InAttributeDesc.Name, nullptr, bInAllowsInterpolation)
	, CachedDesc(InAttributeDesc)
	, UnderlyingProperty(MakeShared<FPCGAttributeProperty>(CachedDesc))
{
	// @todo_pcg support multi-containers
	if (!ensure(CachedDesc.ContainerTypes.Num() <= 1))
	{
		UnderlyingProperty.Reset();
		CachedDesc = FPCGMetadataAttributeDesc{};
		return;
	}

	Init();
}

FPCGMetadataAttributeGeneric::FPCGMetadataAttributeGeneric(TNotNull<const FPCGMetadataAttributeGeneric*> InParent, FPCGMetadataDomain* InMetadata, bool bInAllowsInterpolation, TOptional<FName> InName)
	: FPCGMetadataAttributeBase(InMetadata, InName.Get(InParent->CachedDesc.Name), InParent, bInAllowsInterpolation)
	, CachedDesc(InParent->CachedDesc)
	, UnderlyingProperty(InParent->UnderlyingProperty)
{
	CachedDesc.Name = InName.Get(InParent->CachedDesc.Name);

	// @todo_pcg: Should we init there so we always have a default value like before?
	Init();

	ValueKeyOffset = InParent->GetValueKeyOffsetForChild();

	if (ensure(DefaultValue.IsValid()) && ensure(InParent->DefaultValue.IsValid()))
	{
		// Copy the default value from the parent.
		DefaultValue.CopyFrom(InParent->DefaultValue.GetRawPtr());
	}
}

FPCGMetadataAttributeGeneric::FPCGMetadataAttributeGeneric(const FPCGMetadataAttributeDesc& InAttributeDesc, const FPCGMetadataAttributeGeneric* InParent, FPCGMetadataDomain* InMetadata, bool bInAllowsInterpolation)
	: FPCGMetadataAttributeBase(InMetadata, InAttributeDesc.Name, InParent, bInAllowsInterpolation)
	, CachedDesc(InAttributeDesc)
	, UnderlyingProperty(InParent ? InParent->UnderlyingProperty : MakeShared<FPCGAttributeProperty>(CachedDesc))
{
	check(!InParent || InParent->GetAttributeDesc().IsSameType(CachedDesc));

	// @todo_pcg: Should we init there so we always have a default value like before?
	Init();

	ValueKeyOffset = InParent ? InParent->GetValueKeyOffsetForChild() : 0;

	if (InParent && ensure(DefaultValue.IsValid()) && ensure(InParent->DefaultValue.IsValid()))
	{
		// Copy the default value from the parent.
		DefaultValue.CopyFrom(InParent->DefaultValue.GetRawPtr());
	}
}

FPCGMetadataAttributeGeneric::~FPCGMetadataAttributeGeneric()
{
	// We need to make sure to empty the array so the elements are destroyed and the memory is freed.
	if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); ensure(Values.IsEmpty() || Helper.IsSet()) && Helper)
	{
		Helper->EmptyValues();
	}
}

void FPCGMetadataAttributeGeneric::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const
{
	FPCGMetadataAttributeBase::GetResourceSizeEx(CumulativeResourceSize);

	PCG::TSharedScopeLock ReadLock(ValueLock);
	// Note - can replace this with serialize call once it's there.
	FArchiveCountMem Archive(nullptr);
	// Serialize desc
	FPCGMetadataAttributeDesc::StaticStruct()->SerializeItem(FStructuredArchiveFromArchive(Archive).GetSlot(), const_cast<FPCGMetadataAttributeDesc*>(&CachedDesc), /*Defaults*/nullptr);

	if (UnderlyingProperty && UnderlyingProperty->Property)
	{
		if (UnderlyingProperty->Property->Inner && DefaultValue.GetRawPtr())
		{
			// Serialize default value
			UnderlyingProperty->Property->Inner->SerializeItem(FStructuredArchiveFromArchive(Archive).GetSlot(), const_cast<void*>(DefaultValue.GetRawPtr()), /*Defaults*/nullptr);
		}

		// Serialize values
		UnderlyingProperty->Property->SerializeItem(FStructuredArchiveFromArchive(Archive).GetSlot(), const_cast<FScriptArray*>(&Values), /*Defaults*/nullptr);
	}

	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(Archive.GetNum());
}

PCGMetadataValueKey FPCGMetadataAttributeGeneric::GetValueKeyOffsetForChild() const
{
	PCG::TSharedScopeLock ReadLock(ValueLock);
	return Values.Num() + ValueKeyOffset;
}

void FPCGMetadataAttributeGeneric::Serialize(FPCGMetadataDomain* InMetadata, FArchive& InArchive)
{
	FPCGMetadataAttributeBase::Serialize(InMetadata, InArchive);

	// If we don't have a parent, we need to serialize the CachedDesc
	if (!Parent)
	{
		FPCGMetadataAttributeDesc::StaticStruct()->SerializeItem(FStructuredArchiveFromArchive(InArchive).GetSlot(), &CachedDesc, /*Defaults*/nullptr);
		if (InArchive.IsLoading() && !UnderlyingProperty)
		{
			UnderlyingProperty = MakeShared<FPCGAttributeProperty>(CachedDesc);
		}
	}
	else if (InArchive.IsLoading() && ensure(Parent->IsGeneric()))
	{
		const FPCGMetadataAttributeGeneric* GenericParent = static_cast<const FPCGMetadataAttributeGeneric*>(Parent);
		CachedDesc = GenericParent->CachedDesc;
		CachedDesc.Name = Name;
		UnderlyingProperty = GenericParent->UnderlyingProperty;
	}

	if (InArchive.IsLoading() && !DefaultValue.IsValid())
	{
		// Initialize the attribute
		Init();
	}

	if (UnderlyingProperty && UnderlyingProperty->IsValid())
	{
		// Then serialize the default value
		if (DefaultValue.IsValid())
		{
			UnderlyingProperty->Property->Inner->SerializeItem(FStructuredArchiveFromArchive(InArchive).GetSlot(), DefaultValue.GetRawPtr(), /*Defaults*/nullptr);
		}

		// And finally serialize the values
		UnderlyingProperty->Property->SerializeItem(FStructuredArchiveFromArchive(InArchive).GetSlot(), &Values, /*Defaults*/nullptr);

		if (InArchive.IsLoading())
		{
			ValueKeyOffset = GetParent() ? GetParent()->GetValueKeyOffsetForChild() : 0;
		}
	}
}

void FPCGMetadataAttributeGeneric::AddReferencedObjects(FReferenceCollector& Collector)
{
	// @todo_pcg: We should register all the stored objects
	// We'll have to see the cost of this, and if we don't hold object references for too long.
}

bool FPCGMetadataAttributeGeneric::IsSingleValue() const
{
	return CachedDesc.ContainerTypes.IsEmpty() || CachedDesc.ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::None;
}

bool FPCGMetadataAttributeGeneric::IsArray() const
{
	return !CachedDesc.ContainerTypes.IsEmpty() && CachedDesc.ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::Array;
}

bool FPCGMetadataAttributeGeneric::IsSet() const
{
	return !CachedDesc.ContainerTypes.IsEmpty() && CachedDesc.ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::Set;
}

bool FPCGMetadataAttributeGeneric::IsMap() const
{
	return !CachedDesc.ContainerTypes.IsEmpty() && CachedDesc.ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::Map;
}

TArray<PCGMetadataValueKey> FPCGMetadataAttributeGeneric::AddValues_Internal(const PCG::Private::FInValues& InValues, int32 Count, int32 ExistingIndex, bool bLockless)
{
	using namespace PCG::Private;

	TArray<PCGMetadataValueKey> ValueKeys;

	int32 FirstValueIndex = INDEX_NONE;

	TOptional<FScriptArrayHelper> Helper = MakeArrayHelper();
	if (!Helper.IsSet() || Count <= 0)
	{
		return ValueKeys;
	}

	// Hard-requirement that when we write to the default value, we can only write a single value
	if (!ensure(ExistingIndex != ExistingIndexForDefaultValue || Count == 1))
	{
		Count = 1;
	}

	{
		PCG::TUniqueScopeLock WriteLock(ValueLock, /*bShouldLock=*/!bLockless);
		if (ExistingIndex == INDEX_NONE)
		{
			check(!bLockless);
			FirstValueIndex = AllocateValues_Unsafe(Count);
		}
		else if (ExistingIndex != ExistingIndexForDefaultValue)
		{
			// Expected to be already allocated.
			check(Helper->Num() >= ExistingIndex + Count);
			FirstValueIndex = ExistingIndex;
		}
		else
		{
			// Expected the default value to always be allocated.
			check(DefaultValue.GetRawPtr() != nullptr)
			FirstValueIndex = ExistingIndex;
		}

		check(FirstValueIndex != INDEX_NONE);

		auto GetRawPtr = [this, &Helper, FirstValueIndex](const int32 Index)
		{
			return FirstValueIndex == ExistingIndexForDefaultValue ? DefaultValue.GetRawPtr() : Helper->GetRawPtr(Index);
		};

		Visit([this, &GetRawPtr, FirstValueIndex, Count](auto&& Value)
			{
				using T = std::decay_t<decltype(Value)>;
				if constexpr(std::is_same_v<T, FInValuesByValue>)
				{
					const void* SrcPtr = Value.InValues;
					void* DestPtr = GetRawPtr(FirstValueIndex);
					UnderlyingProperty->Copy(DestPtr, SrcPtr, Count);
				}
				else if constexpr(std::is_same_v<T, FInValuesByValueSubset>)
				{
					for (int32 i = 0; i < Value.Indices.Num(); ++i)
					{
						const void* SrcPtr = UnderlyingProperty->GetPtrInArray(Value.InValues,  Value.Indices[i]);
						void* DestPtr = GetRawPtr(FirstValueIndex + i);
						UnderlyingProperty->Copy(DestPtr, SrcPtr, 1);
					}
				}
				else if constexpr (std::is_same_v<T, FInValuesAsSet>)
				{
					const FSetProperty* InnerProperty = CastFieldChecked<FSetProperty>(UnderlyingProperty->Property->Inner);
					for (int32 i = 0; i < Count; ++i)
					{
						FScriptSetHelper OtherHelper(InnerProperty, GetRawPtr(FirstValueIndex + i));
						const int32 Num = Value.InValues[i].Num();

						for (int j = 0; j < Num; ++j)
						{
							OtherHelper.AddElement(Value.InValues[i][j]);
						}
						}
				}
				else if constexpr (std::is_same_v<T, FInValuesAsMap>)
				{
					const FMapProperty* InnerProperty = CastFieldChecked<FMapProperty>(UnderlyingProperty->Property->Inner);
					for (int32 i = 0; i < Count; ++i)
					{
						FScriptMapHelper OtherHelper(InnerProperty, GetRawPtr(FirstValueIndex + i));
						const int32 Num = Value.InValues[i].Num();

						for (int j = 0; j < Num; ++j)
						{
							OtherHelper.AddPair(Value.InValues[i][j].Key, Value.InValues[i][j].Value);
						}
						}
				}
				else if constexpr (std::is_same_v<T, FInValuesAsArray>)
				{
					const FArrayProperty* InnerProperty = CastFieldChecked<FArrayProperty>(UnderlyingProperty->Property->Inner);
					for (int32 i = 0; i < Count; ++i)
					{
						FScriptArrayHelper OtherHelper(InnerProperty, GetRawPtr(FirstValueIndex + i));
						const int32 Num = Value.InValues[i].template Get<1>();
						if (InnerProperty->HasAnyPropertyFlags(CPF_IsPlainOldData))
						{
							OtherHelper.AddUninitializedValues(Num);
						}
						else
						{
							OtherHelper.AddValues(Num);
						}

						PCG::Private::CopyArray(InnerProperty, OtherHelper.GetRawPtr(), Value.InValues[i].template Get<0>(), Num);
					}
				}
				else
				{
					static_assert(!std::is_same_v<T, T>, "Missing variant case for AddValues_Internal");
				}
			}, InValues);
	}

	ValueKeys.SetNum(Count);
	for (int ValueIndex = 0; ValueIndex < Count; ++ValueIndex)
	{
		ValueKeys[ValueIndex] = ValueKeyOffset + FirstValueIndex + ValueIndex;
	}

	return ValueKeys;
}

TArray<PCGMetadataValueKey> FPCGMetadataAttributeGeneric::AddCompressedValues(PCG::Private::FInValuesByValue InUniqueValues, TArray<PCGMetadataValueKey>& FoundValueKeys)
{
	using namespace PCG::Private;

	const bool bHasDuplicateValues = (InUniqueValues.Count != FoundValueKeys.Num());

	TArray<PCGMetadataValueKey> FoundUniqueValueKeys;
	TArray<PCGMetadataValueKey>& FoundKeys = (bHasDuplicateValues ? FoundUniqueValueKeys : FoundValueKeys);

	// Implementation note: when we don't have any duplicate values, the previously-set values in FoundValueKeys will be wiped out - this is intended
	const bool bAtLeastOneValueNotFound = !FindValues(FoundKeys, InUniqueValues);

	if (bAtLeastOneValueNotFound)
	{
		FInValuesByValueSubset ValueSubset{};
		ValueSubset.InValues = InUniqueValues.InValues;
		ValueSubset.Indices.Reserve(InUniqueValues.Count);

		for (int ValueIndex = 0; ValueIndex < InUniqueValues.Count; ++ValueIndex)
		{
			if (FoundKeys[ValueIndex] == PCGNotFoundValueKey)
			{
				ValueSubset.Indices.Add(ValueIndex);
			}
		}

		const int32 Count = ValueSubset.Indices.Num();
		TArray<PCGMetadataValueKey> NewValueKeys = AddValues_Internal(FInValues{TInPlaceType<FInValuesByValueSubset>{}, MoveTemp(ValueSubset)}, Count);

		int32 NewlyAddedValueKeyIndex = 0;
		for (int ValueIndex = 0; ValueIndex < InUniqueValues.Count; ++ValueIndex)
		{
			if (FoundKeys[ValueIndex] == PCGNotFoundValueKey)
			{
				FoundKeys[ValueIndex] = NewValueKeys[NewlyAddedValueKeyIndex++];
			}
		}
	}

	// Remap to full array if needed
	if (bHasDuplicateValues)
	{
		for (PCGMetadataValueKey& ValueToRemap : FoundValueKeys)
		{
			ValueToRemap = FoundUniqueValueKeys[ValueToRemap];
		}
	}

	return FoundValueKeys;
}

bool FPCGMetadataAttributeGeneric::FindValues(TArray<PCGMetadataValueKey>& OutValueKeys, const PCG::Private::FInValuesByValue& InValues) const
{
	OutValueKeys.Init(PCGNotFoundValueKey, InValues.Count);

	return FindValues(MakeArrayView(OutValueKeys), InValues);
}

bool FPCGMetadataAttributeGeneric::FindValues(TArrayView<PCGMetadataValueKey> OutValueKeys, const PCG::Private::FInValuesByValue& InValues) const
{
	check(OutValueKeys.Num() == InValues.Count);
	int ValueKeysSet = 0;
	FindValuesInternal(InValues, OutValueKeys, ValueKeysSet, /*bIsRoot=*/true);

	return (ValueKeysSet == InValues.Count);
}

void FPCGMetadataAttributeGeneric::FindValuesInternal(const PCG::Private::FInValuesByValue& InValues, TArrayView<PCGMetadataValueKey> ValueKeys, int& ValueKeysSet, bool bIsRoot) const
{
	using namespace PCG::Private;

	check(InValues.Count == ValueKeys.Num());

	if (!ensure(UnderlyingProperty))
	{
		return;
	}

	auto Compare = [this, &InValues](int32 InValueIndex, PCGMetadataValueKey ValueKey)
	{
		const void* Value1 = GetReadAddressForValueKey_Unsafe(ValueKey);
		const void* Value2 = UnderlyingProperty->GetPtrInArray(InValues.InValues, InValueIndex);

		if (Value1 == nullptr || Value2 == nullptr)
		{
			return false;
		}

		return UnderlyingProperty->Property->Inner->Identical(Value1, Value2);
	};

	if (bIsRoot)
	{
		for (int ValueIndex = 0; ValueIndex < InValues.Count; ++ValueIndex)
		{
			if (Compare(ValueIndex, PCGDefaultValueKey))
			{
				ValueKeys[ValueIndex] = PCGDefaultValueKey;
				++ValueKeysSet;
			}
		}
	}

	if (ValueKeysSet != InValues.Count)
	{
		const FPCGMetadataAttributeBase* ThisParent = GetParent();
		if (ThisParent && ThisParent->IsGeneric())
		{
			static_cast<const FPCGMetadataAttributeGeneric*>(ThisParent)->FindValuesInternal(InValues, ValueKeys, ValueKeysSet, /*bRoot=*/false);
		}
	}

	if (ValueKeysSet != InValues.Count)
	{
		PCG::TSharedScopeLock ReadLock(ValueLock, /*bShouldLock=*/bIsRoot);
		for (int ValueIndex = 0; ValueIndex < InValues.Count; ++ValueIndex)
		{
			if (ValueKeys[ValueIndex] != PCGNotFoundValueKey)
			{
				continue;
			}

			for (PCGMetadataValueKey ValueKey = 0; ValueKey < Values.Num(); ++ValueKey)
			{
				const PCGMetadataValueKey OffsetKey = ValueKey + ValueKeyOffset;
				if (Compare(ValueIndex, OffsetKey))
				{
					ValueKeys[ValueIndex] = OffsetKey;
					++ValueKeysSet;
					break;
				}
			}
		}
	}
}

void FPCGMetadataAttributeGeneric::Init()
{
	if (!ensure(UnderlyingProperty) || !ensure(!DefaultValue.IsValid()) || !UnderlyingProperty->IsValid())
	{
		return;
	}

	// In order to be consistent between multiple equivalent descriptors, we will convert structs that matches a predefined type.
	CachedDesc.FixLegacyTypeId();

	// Initialize the default value
	DefaultValue.Init(UnderlyingProperty);

	TypeId = static_cast<int16>(CachedDesc.ValueType);
}

void FPCGMetadataAttributeGeneric::Flatten()
{
	// Implementation notes:
	// We don't need to flatten the EntryToValueKeyMap - this will have been taken care of in the metadata flatten

	// Flatten values, from root to current attribute
	if (Parent && UnderlyingProperty)
	{
		PCG::TUniqueScopeLock WriteLock(ValueLock);

		TArray<const FScriptArray*> OriginalValues;

		int32 ValueCount = 0;

		const FPCGMetadataAttributeGeneric* Current = this;
		while (Current)
		{
			ValueCount += Current->Values.Num();
			OriginalValues.Add(&Current->Values);

			if (Current->Parent && Current->Parent->IsGeneric())
			{
				Current = static_cast<const FPCGMetadataAttributeGeneric*>(Current->Parent);
			}
			else
			{
				Current = nullptr;
			}
		}

		// Swap the current values to an empty one
		FScriptArray NewValues{};
		FScriptArrayHelper NewValuesHelper{UnderlyingProperty->Property.Get(), &NewValues};

		if (UnderlyingProperty->bIsPlainOldData)
		{
			NewValuesHelper.AddUninitializedValues(ValueCount);
		}
		else
		{
			NewValuesHelper.AddValues(ValueCount);
		}

		// Then copy all the values in reverse order (oldest first)
		int32 Count = 0;
		for (int32 ValuesIndex = OriginalValues.Num() - 1; ValuesIndex >= 0; --ValuesIndex)
		{
			FScriptArrayHelper OtherHelper{UnderlyingProperty->Property.Get(), OriginalValues[ValuesIndex]};
			const int32 OtherCount = OtherHelper.Num();
			UnderlyingProperty->Copy(NewValuesHelper.GetRawPtr(Count), OtherHelper.GetRawPtr(0), /*Count=*/OtherCount);
			Count += OtherCount;
		}

		// Finally move the new values in place of the old values.
		if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); ensure(Helper.IsSet()))
		{
			Helper->MoveAssign(&NewValues);
		}
	}

	// Reset value offset, and lose parent
	ValueKeyOffset = 0;
	Parent = nullptr;
}

void FPCGMetadataAttributeGeneric::FlattenAndCompress(const TArrayView<const PCGMetadataEntryKey>& InEntryKeysToKeep)
{
	// No entries, we can just delete everything in the attribute.
	if (InEntryKeysToKeep.IsEmpty() || !UnderlyingProperty)
	{
		Reset();
		return;
	}

	TArray<PCGMetadataValueKey> AllValueKeys;
	TArray<PCGMetadataValueKey> AllUniqueValueKeys;
	AllValueKeys.Reserve(InEntryKeysToKeep.Num());
	bool bUseValueKeys = UsesValueKeys();
	if (bUseValueKeys)
	{
		AllUniqueValueKeys.Reserve(InEntryKeysToKeep.Num());
	}

	// First gather all value keys associated with the entry keys to keep.
	// If we compress data, we also store the unique value keys used (that is not default).
	for (const PCGMetadataEntryKey& EntryKey : InEntryKeysToKeep)
	{
		AllValueKeys.Add(GetValueKey(EntryKey));
		if (bUseValueKeys)
		{
			if (AllValueKeys.Last() != PCGDefaultValueKey)
			{
				AllUniqueValueKeys.AddUnique(AllValueKeys.Last());
			}
		}
	}

	// Then for each value key (or unique values keys), gather the value in a NewValues array
	// and also keep a mapping between old value key and new value key.
	// Only done if the old value key is not the default one.

	TMap<PCGMetadataValueKey, PCGMetadataValueKey> ValueKeyMapping;
	FScriptArray NewValues{};
	FScriptArrayHelper NewValuesHelper{UnderlyingProperty->Property.Get(), &NewValues};

	const TArray<PCGMetadataValueKey>& AllValueKeysRef = !bUseValueKeys ? AllValueKeys : AllUniqueValueKeys;
	if (UnderlyingProperty->bIsPlainOldData)
	{
		NewValuesHelper.AddUninitializedValues(AllValueKeysRef.Num());
	}
	else
	{
		NewValuesHelper.AddValues(AllValueKeysRef.Num());
	}

	ValueKeyMapping.Reserve(AllValueKeysRef.Num());

	int32 Count = 0;
	for (PCGMetadataValueKey ValueKey : AllValueKeysRef)
	{
		if (ValueKey != PCGDefaultValueKey)
		{
			ValueKeyMapping.Add(ValueKey, Count);

			// @todo_pcg: Improve to find all contiguous values before copying.
			const void* SrcPtr = GetReadAddressForValueKey_Unsafe(ValueKey);
			UnderlyingProperty->Copy(NewValuesHelper.GetRawPtr(Count++), SrcPtr, /*Count=*/1);
		}
	}

	// Move the new values in place of the old values.
	if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); ensure(Helper.IsSet()))
	{
		PCG::TUniqueScopeLock WriteLock(ValueLock);
		Helper->MoveAssign(&NewValues);
	}

	// And finally, create a new entry to value mapping.
	// Logic is that each entry to keep will have their "index" as new entry key
	// (like if the entries to keep are [25, 47, 54], the new entries would be [0, 1, 2]).
	// So the operation is:
	// All pairs Old EK -> Old VK transform to New EK -> New VK.
	TMap<PCGMetadataEntryKey, PCGMetadataValueKey> NewMap;
	for (int32 i = 0; i < InEntryKeysToKeep.Num(); ++i)
	{
		PCGMetadataValueKey ValueKey = AllValueKeys[i];
		if (ValueKey != PCGDefaultValueKey && ensure(InEntryKeysToKeep[i] != PCGInvalidEntryKey))
		{
			NewMap.Add(i, ValueKeyMapping[ValueKey]);
		}
	}

	// And move the map.
	{
		PCG::TUniqueScopeLock WriteLock(EntryMapLock);
		EntryToValueKeyMap = MoveTemp(NewMap);
	}

	// At the end, reset value offset, and lose parent.
	ValueKeyOffset = 0;
	Parent = nullptr;
}

void FPCGMetadataAttributeGeneric::Reset()
{
	ValueKeyOffset = 0;
	Parent = nullptr;

	{
		PCG::TUniqueScopeLock WriteLock(EntryMapLock);
		EntryToValueKeyMap.Empty();
	}

	if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); Helper.IsSet())
	{
		PCG::TUniqueScopeLock WriteLock(ValueLock);
		Helper->EmptyValues();
	}
}

FPCGMetadataAttributeBase* FPCGMetadataAttributeGeneric::Copy(FName NewName, FPCGMetadataDomain* InMetadata, bool bKeepParent, bool bCopyEntries, bool bCopyValues) const
{
	// If we copy an attribute where we don't want to keep the parent, while copying entries and/or values, we'll lose data.
	// In that case, we will copy all the data from this attribute and all its ancestors.

	// We can't keep the parent if we don't have the same root.
	checkSlow(!bKeepParent || PCGMetadataHelpers::HasSameRoot(Metadata, InMetadata));

	// Validate that the new name is valid
	if (!IsValidName(NewName))
	{
		UE_LOG(LogPCG, Error, TEXT("Try to create a new attribute with an invalid name: %s"), *NewName.ToString());
		return nullptr;
	}

	// This copies to a new attribute.
	FPCGMetadataAttributeGeneric* AttributeCopy = nullptr;
	if (bKeepParent)
	{
		AttributeCopy = new FPCGMetadataAttributeGeneric(this, InMetadata, bAllowsInterpolation, NewName);
	}
	else
	{
		FPCGMetadataAttributeDesc NewDesc = CachedDesc;
		NewDesc.Name = NewName;
		AttributeCopy = new FPCGMetadataAttributeGeneric(NewDesc, InMetadata, bAllowsInterpolation);
	}

	CopyInternal(AttributeCopy, bKeepParent, bCopyEntries, bCopyValues);

	return AttributeCopy;
}

FPCGMetadataAttributeBase* FPCGMetadataAttributeGeneric::Copy(FName NewName, UPCGMetadata* InMetadata, bool bKeepParent, bool bCopyEntries,
	bool bCopyValues) const
{
	return Copy(NewName, InMetadata ? InMetadata->GetDefaultMetadataDomain() : nullptr, bKeepParent, bCopyEntries, bCopyValues);
}

FPCGMetadataAttributeBase* FPCGMetadataAttributeGeneric::CopyToAnotherType(int16 Type) const
{
	// This was done to support casting from one type to another, where we knew at compile time both types (source and target).
	// Without it, we would need a way at runtime to know what is compatible and how to convert the values. In the meantime, this is not supported.
	return nullptr;
}

void FPCGMetadataAttributeGeneric::CopyInternal(FPCGMetadataAttributeGeneric* NewAttribute, bool bKeepParent, bool bCopyEntries, bool bCopyValues, FCopyFunctor CopyFunctor) const
{
	check(NewAttribute);

	if (!CopyFunctor)
	{
		// If we do not have an explicit functor, just use the default copy.
		CopyFunctor = [&UnderlyingProperty = this->UnderlyingProperty](void* DestData, const void* SrcData, const int32 Count)
		{
			UnderlyingProperty->Copy(DestData, SrcData, Count);
		};
	}

	check(CopyFunctor);

	if (ensure(DefaultValue.IsValid()) && ensure(NewAttribute->DefaultValue.IsValid()))
	{
		// Copy this default value to the attribute copy.
		CopyFunctor(NewAttribute->DefaultValue.GetRawPtr(), DefaultValue.GetRawPtr(), 1);
	}

	// Gather the chain of parents if we don't keep the parent and we want to copy entries/values.
	// We always have at least one item, "this".
	TArray<const FPCGMetadataAttributeGeneric*, TInlineAllocator<2>> Parents = { this };
	if (!bKeepParent && (bCopyEntries || bCopyValues))
	{
		const FPCGMetadataDomain* CurrentMetadata = Metadata;
		const FPCGMetadataAttributeGeneric* Current = this;

		const FPCGMetadataDomain* ParentMetadata = PCGMetadataHelpers::GetParentMetadata(CurrentMetadata);
		while (ParentMetadata && Current->Parent)
		{
			CurrentMetadata = ParentMetadata;
			Current = static_cast<const FPCGMetadataAttributeGeneric*>(Current->Parent);
			Parents.Add(Current);

			ParentMetadata = PCGMetadataHelpers::GetParentMetadata(CurrentMetadata);
		}
	}

	if (bCopyEntries)
	{
		// We go backwards, since we need to preserve order (root -> this)
		// Latest entry in our Parents array is the root.
		for (int32 i = Parents.Num() - 1; i >= 0; --i)
		{
			const FPCGMetadataAttributeGeneric* Current = Parents[i];

			// Only need to lock if Current == this, since the parents are assumed to be const.
			PCG::TSharedScopeLock ReadLock(Current->EntryMapLock, /*bShouldLock=*/Current == this);
			NewAttribute->EntryToValueKeyMap.Append(Current->EntryToValueKeyMap);
		}
	}

	if (bCopyValues)
	{
		// We go backwards, since we need to preserve order (root -> this)
		// Latest entry in our Parents array is the root.
		if (TOptional<FScriptArrayHelper> Helper = NewAttribute->MakeArrayHelper(); Helper.IsSet())
		{
			// Make sure to start from a fresh start, as we already have a default value allocated.
			Helper->EmptyValues();

			for (int32 i = Parents.Num() - 1; i >= 0; --i)
			{
				const FPCGMetadataAttributeGeneric* Current = Parents[i];

				// Only need to lock if Current == this, since the parents are assumed to be const.
				PCG::TSharedScopeLock ReadLock(Current->ValueLock, /*bShouldLock=*/Current == this);

				TOptional<FScriptArrayHelper> ParentHelper = Current->MakeArrayHelper();
				if (!ParentHelper.IsSet())
				{
					continue;
				}

				const int32 NumValuesToCopy = ParentHelper->Num();
				if (NumValuesToCopy <= 0)
				{
					continue;
				}

				const int32 StartIndex = NewAttribute->AllocateValues_Unsafe(NumValuesToCopy);

				if (StartIndex == INDEX_NONE)
				{
					continue;
				}

				CopyFunctor(Helper->GetRawPtr(StartIndex), ParentHelper->GetRawPtr(0), NumValuesToCopy);
			}
		}
	}
}

void FPCGMetadataAttributeGeneric::SetValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttribute, PCGMetadataEntryKey InEntryKey)
{
	using namespace PCG::Private;

	if (!InAttribute || !InAttribute->IsGeneric())
	{
		return;
	}

	const FPCGMetadataAttributeGeneric* InAttributeGeneric = static_cast<const FPCGMetadataAttributeGeneric*>(InAttribute);

	TOptional<FScriptArrayHelper> ThisHelper = MakeArrayHelper();
	if (!ThisHelper.IsSet())
	{
		return;
	}

	check(ItemKey != PCGInvalidEntryKey);

	const void* SrcPtr = InAttributeGeneric->GetReadAddressFromEntryKey_Unsafe(InEntryKey);
	if (!SrcPtr)
	{
		return;
	}

	PCGMetadataValueKey ValueKeyToAdd = PCGNotFoundValueKey;

	if (UnderlyingProperty->bCompressData)
	{
		const bool bValueKeyFound = FindValues(MakeArrayView(&ValueKeyToAdd, 1), PCG::Private::FInValuesByValue{SrcPtr, 1});
		check(!bValueKeyFound || ValueKeyToAdd != PCGNotFoundValueKey);
	}

	// If we are not compressed or we haven't find the value, we need to add it.
	if (ValueKeyToAdd == PCGNotFoundValueKey)
	{
		PCG::TUniqueScopeLock WriteLock(ValueLock);

		// Add the value in the buffer
		const int32 NewValueIndex = ThisHelper->AddValue();

		// If InAttributeGeneric == this, SrcPtr might be dangling now because of possible reallocation, so fix it there
		if (InAttributeGeneric == this)
		{
			SrcPtr = InAttributeGeneric->GetReadAddressFromEntryKey_Unsafe(InEntryKey);
		}

		check(SrcPtr);

		ValueKeyToAdd = ValueKeyOffset + NewValueIndex;
		void* DestPtr = ThisHelper->GetRawPtr(NewValueIndex);
		UnderlyingProperty->Copy(DestPtr, SrcPtr);
	}

	if (ensure(ValueKeyToAdd != PCGNotFoundValueKey))
	{
		PCG::TUniqueScopeLock WriteLock(EntryMapLock);
		EntryToValueKeyMap.Emplace(ItemKey, ValueKeyToAdd);
	}
}

void FPCGMetadataAttributeGeneric::SetZeroValue(PCGMetadataEntryKey ItemKey)
{
	// Not supported, will need to be specialized in the templated versions.
}

void FPCGMetadataAttributeGeneric::AccumulateValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttributeA,
	PCGMetadataEntryKey InEntryKeyA, float Weight)
{
	// Not supported, will need to be specialized in the templated versions.
}

void FPCGMetadataAttributeGeneric::SetWeightedValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttribute,
	const TArrayView<const TPair<PCGMetadataEntryKey, float>>& InWeightedKeys)
{
	// Not supported, will need to be specialized in the templated versions.
}

void FPCGMetadataAttributeGeneric::SetValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttributeA,
	PCGMetadataEntryKey InEntryKeyA, const FPCGMetadataAttributeBase* InAttributeB, PCGMetadataEntryKey InEntryKeyB, EPCGMetadataOp Op)
{
	// Not supported, will need to be specialized in the templated versions.
}

bool FPCGMetadataAttributeGeneric::IsEqualToDefaultValue(PCGMetadataValueKey ValueKey) const
{
	if (ValueKey == PCGDefaultValueKey)
	{
		return true;
	}

	if (ensure(UnderlyingProperty) && UnderlyingProperty->bCompressData)
	{
		return false;
	}
	else
	{
		return AreValuesEqual(ValueKey, PCGDefaultValueKey);
	}
}

void FPCGMetadataAttributeGeneric::SetDefaultValueToFirstEntry()
{
	if (Values.Num() == 0 || Values.Num() > 1 || !ensure(UnderlyingProperty) || !DefaultValue.IsValid())
	{
		return;
	}

	{
		PCG::TUniqueScopeLock WriteLock(ValueLock);

		// First value key of this attribute.
		const void* SrcPtr = GetReadAddressForValueKey_Unsafe(ValueKeyOffset);
		if (!SrcPtr)
		{
			return;
		}

		void* DestPtr = DefaultValue.GetRawPtr();

		UnderlyingProperty->Copy(DestPtr, SrcPtr);
	}
}

bool FPCGMetadataAttributeGeneric::UsesValueKeys() const
{
	return ensure(UnderlyingProperty) ? UnderlyingProperty->bCompressData : false;
}

bool FPCGMetadataAttributeGeneric::AreValuesEqualForEntryKeys(PCGMetadataEntryKey EntryKey1, PCGMetadataEntryKey EntryKey2) const
{
	return AreValuesEqual(GetValueKey(EntryKey1), GetValueKey(EntryKey2));
}

bool FPCGMetadataAttributeGeneric::AreValuesEqual(PCGMetadataValueKey ValueKey1, PCGMetadataValueKey ValueKey2) const
{
	if (!ensure(UnderlyingProperty))
	{
		return false;
	}

	if (ValueKey1 == ValueKey2)
	{
		return true;
	}

	{
		PCG::TSharedScopeLock ReadLock(ValueLock);

		const void* Value1 = GetReadAddressForValueKey_Unsafe(ValueKey1);
		const void* Value2 = GetReadAddressForValueKey_Unsafe(ValueKey2);

		if (Value1 == nullptr || Value2 == nullptr)
		{
			return false;
		}

		return UnderlyingProperty->Property->Inner->Identical(Value1, Value2);
	}
}

/**
 * In this function, we want to gather all the values are that given by the values keys, but only those who are at this level (aka. ValueKey >= ValueKeyOffset).
 * UnretrievedValues will hold all the values that didn't managed to get because they are stored higher in the attribute hierarchy. The algorithm stops when
 * all the values are retrieved.
 * Extraction of the values will depend on the FOutValues variant, since we need to distinguished between those 5 possibilities:
 * - Output by Values (copy)
 * - Output by Pointer
 * - Output as Array
 * - Output as Set
 * - Output as Map
 *
 * On top of that, in order to reduce as much as we can virtual function calls, we also track for the different un-retrieved values if they are contiguous in memory, for input AND output.
 * Values are contiguous in memory if their index in the output array are contiguous AND the values keys associated with them are also contiguous.
 * For example, if we have indices {0, 1, 2, 5} (because we still haven't retrieved values for those indices), and we have value keys {1, 2, 8, 9}, we have a contiguous
 * range for the first two (their indices AND values keys are contiguous), but not for the rest.
 * So we can do 3 extractions (in this example [Index:ValueKey]): [0:1 ,1:2], [2:8] and [5:9] and optimize the first one to reduce the number of virtual calls.
 */
void FPCGMetadataAttributeGeneric::GetValues_Internal(const TArrayView<const PCGMetadataValueKey> ValueKeys, PCG::Private::FOutValues OutValues, TBitArray<>& UnretrievedValues) const
{
	using namespace PCG::Private;

	bool bFoundAllKeys = true;
	TConstSetBitIterator<> It(UnretrievedValues);
	if (!It)
	{
		return;
	}

	const FPCGMetadataAttributeGeneric* ThisParent = static_cast<const FPCGMetadataAttributeGeneric*>(GetParent());
	TOptional<FScriptArrayHelper> Helper = MakeArrayHelper();
	if (!Helper)
	{
		return;
	}

	{
		PCG::TSharedScopeLock ReadLock(ValueLock);

		struct FContinuousRange
		{
			void Reset()
			{
				StartIndex = INDEX_NONE;
				StartValueKey = INDEX_NONE;
				Count = 0;
			}

			void Init(int32 InStartIndex, int64 InStartValueKey)
			{
				StartIndex = InStartIndex;
				StartValueKey = InStartValueKey;
				Count = 1;
			}

			int32 StartIndex = INDEX_NONE;
			int64 StartValueKey = INDEX_NONE;
			int32 Count = 0;
		};

		FContinuousRange ContinuousRange{};

		auto RetrieveValues = [this, &OutValues, &Helper](FContinuousRange& Range)
		{
			const uint8* SrcPtr = nullptr;
			if (Range.StartValueKey == PCG::Private::ExistingIndexForDefaultValue)
			{
				check(Range.Count == 1);
				SrcPtr = static_cast<const uint8*>(DefaultValue.GetRawPtr());
			}
			else
			{
				SrcPtr = Helper->GetRawPtr(Range.StartValueKey);
			}

			check(SrcPtr);

			// Since the values are stored in an array, they are all contiguous in memory so we can just do pointer arithmetic using the
			// element size.
			auto ApplyOnLoop = [this, &Range, SrcPtr](auto Func)
			{
				for (int32 i = 0; i < Range.Count; ++i)
				{
					Func(static_cast<const uint8*>(UnderlyingProperty->GetPtrInArray(SrcPtr, i)), Range.StartIndex + i);
				}
			};

			Visit([this, &ApplyOnLoop, SrcPtr, &Range](auto&& OutValue)
				{
					using T = std::decay_t<decltype(OutValue)>;
					if constexpr (std::is_same_v<T, FOutValuesAsArray>)
					{
						ApplyOnLoop([this, &OutValue](const uint8* SrcPtr, int32 Index)
						{
							FScriptArrayHelper OtherHelper(static_cast<FArrayProperty*>(UnderlyingProperty->Property->Inner), SrcPtr);
							OutValue.OutValues[Index].template Get<0>() = OtherHelper.GetRawPtr();
							OutValue.OutValues[Index].template Get<1>() = OtherHelper.Num();
						});
					}
					else if constexpr (std::is_same_v<T, FOutValuesAsSet>)
					{
						ApplyOnLoop([this, &OutValue](const uint8* SrcPtr, int32 Index)
						{
							new (OutValue.OutValues[Index]) FScriptSetHelper(static_cast<FSetProperty*>(UnderlyingProperty->Property->Inner), SrcPtr);
						});
					}
					else if constexpr (std::is_same_v<T, FOutValuesAsMap>)
					{
						ApplyOnLoop([this, &OutValue](const uint8* SrcPtr, int32 Index)
						{
							new (OutValue.OutValues[Index]) FScriptMapHelper(static_cast<FMapProperty*>(UnderlyingProperty->Property->Inner), SrcPtr);
						});
					}
					else if constexpr (std::is_same_v<T, FOutValuesByPtr>)
					{
						ApplyOnLoop([this, &OutValue](const uint8* SrcPtr, int32 Index)
						{
							OutValue.OutValues[Index] = SrcPtr;
						});
					}
					else if constexpr (std::is_same_v<T, FOutValuesByValue>)
					{
						void* DestPtr = const_cast<void*>(UnderlyingProperty->GetPtrInArray(OutValue.OutValues, Range.StartIndex));
						UnderlyingProperty->Copy(DestPtr, SrcPtr, Range.Count);
					}
					else
					{
						static_assert(!std::is_same_v<T, T>, "Missing variant case for GetValues_Internal");
					}
			}, OutValues);
		};

		for (; It; ++It)
		{
			const int32 Index = It.GetIndex();
			const PCGMetadataValueKey ValueKey = ValueKeys[Index];

			int32 ValueKeyIndex = INDEX_NONE;

			if (ValueKey == PCGDefaultValueKey)
			{
				ValueKeyIndex = PCG::Private::ExistingIndexForDefaultValue;
			}
			else if (ValueKey >= ValueKeyOffset)
			{
				int32 ValueIndex = ValueKey - ValueKeyOffset;
				ValueKeyIndex = ValueIndex < Values.Num() ? ValueIndex : PCG::Private::ExistingIndexForDefaultValue;
			}
			else if (!ThisParent)
			{
				ValueKeyIndex = PCG::Private::ExistingIndexForDefaultValue;
			}
			else
			{
				bFoundAllKeys = false;
			}

			if (ValueKeyIndex < 0)
			{
				// Reached the end
				if (ContinuousRange.StartIndex != INDEX_NONE)
				{
					RetrieveValues(ContinuousRange);
					ContinuousRange.Reset();
				}

				// Then copy the default value if the value key is PCG::Private::ExistingIndexForDefaultValue
				if (ValueKeyIndex == PCG::Private::ExistingIndexForDefaultValue)
				{
					ContinuousRange.Init(Index, PCG::Private::ExistingIndexForDefaultValue);
					RetrieveValues(ContinuousRange);
					ContinuousRange.Reset();
				}
			}
			else
			{
				// Check if we are still in the same continuous range. If so, increment and continue. We also need to mark the value as retrieved.
				if (ContinuousRange.StartIndex != INDEX_NONE && ContinuousRange.StartIndex + ContinuousRange.Count == Index && ContinuousRange.StartValueKey + ContinuousRange.Count == ValueKeyIndex)
				{
					ContinuousRange.Count++;
					UnretrievedValues[Index] = false;
					continue;
				}
				else if (ContinuousRange.StartIndex != INDEX_NONE)
				{
					// End of the range
					RetrieveValues(ContinuousRange);
					ContinuousRange.Reset();
				}

				ContinuousRange.Init(Index, ValueKeyIndex);
			}

			// If the value key index is not none, the value was (or will be) retrieved.
			if (ValueKeyIndex != INDEX_NONE)
			{
				UnretrievedValues[Index] = false;
			}
		}

		// One last time
		if (ContinuousRange.StartIndex != INDEX_NONE)
		{
			// End of the range
			RetrieveValues(ContinuousRange);
			ContinuousRange.Reset();
		}
	}

	ensure(ThisParent || bFoundAllKeys);

	if (ThisParent && !bFoundAllKeys)
	{
		ThisParent->GetValues_Internal(ValueKeys, OutValues, UnretrievedValues);
	}
}

FInstancedPropertyBag FPCGMetadataAttributeGeneric::BuildStructForDebug(PCGMetadataEntryKey EntryKey) const
{
	if (!ensure(UnderlyingProperty))
	{
		return {};
	}

	FInstancedPropertyBag Result;

	FPropertyBagPropertyDesc Desc{Name, UnderlyingProperty->Property->Inner};

	const UPropertyBag* PropertyBag = UPropertyBag::GetOrCreateFromDescs(MakeConstArrayView(&Desc, 1));
	Result.InitializeFromBagStruct(PropertyBag);

	const FProperty* ResultProperty = PropertyBag->GetPropertyDescs()[0].CachedProperty;

	void* DestPtr = ResultProperty->ContainerPtrToValuePtr<void>(Result.GetMutableValue().GetMemory());

	{
		PCG::TSharedScopeLock ReadLock(ValueLock);
		if (const void* SrcPtr = GetReadAddressFromEntryKey_Unsafe(EntryKey))
		{
			ResultProperty->CopyCompleteValue(DestPtr, SrcPtr);
		}
	}

	return Result;
}

TOptional<FScriptArrayHelper> FPCGMetadataAttributeGeneric::MakeArrayHelper() const
{
	if (!ensure(UnderlyingProperty) || !UnderlyingProperty->Property)
	{
		return {};
	}

	return FScriptArrayHelper(UnderlyingProperty->Property.Get(), &Values);
}

const void* FPCGMetadataAttributeGeneric::GetReadAddressForValueKey_Unsafe(const PCGMetadataValueKey InValueKey) const
{
	if (InValueKey == PCGDefaultValueKey)
	{
		check(DefaultValue.IsValid());
		return DefaultValue.GetRawPtr();
	}

	if (InValueKey < ValueKeyOffset)
	{
		return ensure(Parent && Parent->IsGeneric()) ? static_cast<const FPCGMetadataAttributeGeneric*>(Parent)->GetReadAddressForValueKey_Unsafe(InValueKey) : nullptr;
	}

	const int32 ValueIndex = InValueKey - ValueKeyOffset;

	TOptional<FScriptArrayHelper> Helper = MakeArrayHelper();
	if (!Helper || ValueIndex >= Values.Num())
	{
		return nullptr;
	}

	return Helper->GetRawPtr(ValueIndex);
}

const void* FPCGMetadataAttributeGeneric::GetReadAddressFromEntryKey_Unsafe(const PCGMetadataEntryKey InEntryKey) const
{
	return GetReadAddressForValueKey_Unsafe(GetValueKey(InEntryKey));
}

void FPCGMetadataAttributeGeneric::SetValueFromProperty(PCGMetadataEntryKey ItemKey, const void* SrcPtr, const FProperty* Property)
{
	using namespace PCG::Private;

	if (!SrcPtr || !Property)
	{
		return;
	}

	if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); Helper.IsSet())
	{
		if (!UnderlyingProperty->Property->Inner->SameType(Property))
		{
			return;
		}

		const int32 ExistingIndex = ItemKey == PCGInvalidEntryKey && ensure(DefaultValue.IsValid()) ? PCG::Private::ExistingIndexForDefaultValue : INDEX_NONE;

		PCGMetadataValueKey ValueKeyToAdd = PCGNotFoundValueKey;

		if (UnderlyingProperty->bCompressData && ItemKey != PCGInvalidEntryKey)
		{
			const bool bValueKeyFound = FindValues(MakeArrayView(&ValueKeyToAdd, 1), FInValuesByValue{SrcPtr, 1});
			check(!bValueKeyFound || ValueKeyToAdd != PCGNotFoundValueKey);
		}

		if (ValueKeyToAdd == PCGNotFoundValueKey)
		{
			SetValuesFromValueKeys({ItemKey}, AddValues_Internal(FInValues{TInPlaceType<FInValuesByValue>{}, SrcPtr, 1}, 1, ExistingIndex), /*bResetDefaultValueOnDefaultValueKey=*/ItemKey==PCGInvalidEntryKey);
		}
		else
		{
			SetValueFromValueKey(ItemKey, ValueKeyToAdd);
		}
	}
}

int32 FPCGMetadataAttributeGeneric::PreallocateValues(TArrayView<PCGMetadataEntryKey*> EntryKeys, bool bLockless)
{
	int32 StartIndex = INDEX_NONE;

	if (!ensure(UnderlyingProperty))
	{
		return StartIndex;
	}

	if (!UnderlyingProperty->bCompressData)
	{
		PCG::TUniqueScopeLock WriteValueLock(ValueLock, /*bShouldLock=*/!bLockless);
		StartIndex = AllocateValues_Unsafe(EntryKeys.Num());
	}

	{
		PCG::TUniqueScopeLock WriteEntryMapLock(EntryMapLock, /*bShouldLock=*/!bLockless);
		EntryToValueKeyMap.Reserve(EntryToValueKeyMap.Num() + EntryKeys.Num());

		if (!UnderlyingProperty->bCompressData && StartIndex != INDEX_NONE)
		{
			for (int32 i = 0; i < EntryKeys.Num(); ++i)
			{
				const PCGMetadataValueKey ValueKey = StartIndex + i + ValueKeyOffset;
				EntryToValueKeyMap.Emplace(*EntryKeys[i], ValueKey);
			}
		}
	}

	return StartIndex;
}

void FPCGMetadataAttributeGeneric::Prepare(int32 Count)
{
	PCG::TUniqueScopeLock Lock(EntryMapLock);
	EntryToValueKeyMap.Reserve(EntryToValueKeyMap.Num() + Count);
}

int32 FPCGMetadataAttributeGeneric::AllocateValues_Unsafe(int32 Count)
{
	if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); Helper.IsSet())
	{
		const int32 StartIndex = Helper->Num();

		if (UnderlyingProperty->bIsPlainOldData)
		{
			Helper->AddUninitializedValues(Count);
		}
		else
		{
			Helper->AddValues(Count);
		}

		return StartIndex;
	}
	else
	{
		return INDEX_NONE;
	}
}
