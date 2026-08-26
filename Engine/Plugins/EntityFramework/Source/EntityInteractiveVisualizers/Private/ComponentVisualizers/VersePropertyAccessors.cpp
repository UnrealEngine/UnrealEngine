// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/VersePropertyAccessors.h"

#include "SpatialMath/Vector3.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/PropertyOptional.h"
#include "VerseVM/VVMNames.h"

namespace UE::InteractiveVisualizers::Entity
{

namespace VersePropertyAccessorsLocals
{
	/** SourceValue must match what Property describes: a double, or a TOptional<double> for the optional form. */
	bool SetPropertyValueWithNotify(UObject& Object, FProperty* Property, const void* SourceValue,
		EPropertyChangeType::Type ChangeType)
	{
		// Overridable serialization propagates by reinstantiation instead. The details panel and
		// UObject::PropagatePostEditChange gate on this; PropertyAccessUtil does not, so the caller must.
		TArray<void*> InheritingInstanceContainers;
		if (Object.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject)
			&& !FOverridableManager::Get().IsEnabled(&Object))
		{
			PropertyAccessUtil::GetArchetypeInstancesInheritingPropertyValue_AsContainerData(
				Property, &Object, InheritingInstanceContainers);
		}

		const EPropertyAccessResultFlags Result = PropertyAccessUtil::SetPropertyValue_InContainer(
			Property, &Object, InheritingInstanceContainers,
			Property, SourceValue, INDEX_NONE,
			PropertyAccessUtil::EditorReadOnlyFlags, PropertyAccessUtil::IsObjectTemplate(&Object),
			[Property, &Object, ChangeType]()
			{
				// Built by hand because SetPropertyValue_Object hard-codes ValueSet.
				return PropertyAccessUtil::BuildBasicChangeNotify(
					Property, &Object, EPropertyAccessChangeNotifyMode::Default, ChangeType);
			});

		return Result == EPropertyAccessResultFlags::Success;
	}
}

FVersePropertyAccessor::FVersePropertyAccessor(FStringView VersePropertyName)
	: PropertyName(::Verse::Names::VersePropToUEFName(VersePropertyName))
{
}

FProperty* FVersePropertyAccessor::FindProperty(const UObject& Object) const
{
	return Object.GetClass()->FindPropertyByName(PropertyName);
}

FProperty* FVerseScalarAccessor::Resolve(const UObject& Object) const
{
	FProperty* Found = FindProperty(Object);

	if (FOptionalProperty* AsOptional = CastField<FOptionalProperty>(Found))
	{
		return AsOptional->GetValueProperty()->IsA<FDoubleProperty>() ? AsOptional : nullptr;
	}

	return (Found != nullptr && Found->IsA<FDoubleProperty>()) ? Found : nullptr;
}

bool FVerseScalarAccessor::IsResolved(const UObject& Object) const
{
	return Resolve(Object) != nullptr;
}

TOptional<double> FVerseScalarAccessor::Read(const UObject& Object) const
{
	const FProperty* Resolved = Resolve(Object);
	if (Resolved == nullptr)
	{
		return {};
	}

	const void* ValueData = Resolved->ContainerPtrToValuePtr<void>(&Object);

	if (const FOptionalProperty* AsOptional = CastField<FOptionalProperty>(Resolved))
	{
		if (!AsOptional->IsSet(ValueData))
		{
			return {};
		}

		return CastFieldChecked<FDoubleProperty>(AsOptional->GetValueProperty())
			->GetPropertyValue(AsOptional->GetValuePointerForRead(ValueData));
	}

	return CastFieldChecked<FDoubleProperty>(Resolved)->GetPropertyValue(ValueData);
}

bool FVerseScalarAccessor::Write(UObject& Object, double NewValue, EPropertyChangeType::Type ChangeType) const
{
	FProperty* Resolved = Resolve(Object);
	if (Resolved == nullptr)
	{
		return false;
	}

	if (Resolved->IsA<FOptionalProperty>())
	{
		// TOptional<double> is the layout the optional property describes.
		const TOptional<double> SourceValue(NewValue);
		return VersePropertyAccessorsLocals::SetPropertyValueWithNotify(
			Object, Resolved, &SourceValue, ChangeType);
	}

	return VersePropertyAccessorsLocals::SetPropertyValueWithNotify(
		Object, Resolved, &NewValue, ChangeType);
}

bool FVerseScalarAccessor::WriteUnset(UObject& Object, EPropertyChangeType::Type ChangeType) const
{
	FProperty* Resolved = Resolve(Object);
	if (Resolved == nullptr || !Resolved->IsA<FOptionalProperty>())
	{
		return false;
	}

	const TOptional<double> SourceValue;
	return VersePropertyAccessorsLocals::SetPropertyValueWithNotify(Object, Resolved, &SourceValue, ChangeType);
}

TOptional<FVector> FVerseVectorAccessor::Read(const UObject& Object) const
{
	// A different field class means the verse declaration has moved on, so report nothing.
	const FStructProperty* Resolved = CastField<FStructProperty>(FindProperty(Object));
	if (Resolved == nullptr || Resolved->Struct != FVVector3::StaticStruct())
	{
		return {};
	}

	return VerseSpatialMath::ToFVector(*Resolved->ContainerPtrToValuePtr<FVVector3>(&Object));
}

bool FVerseVectorAccessor::Write(UObject& Object, const FVector& NewValue, EPropertyChangeType::Type ChangeType) const
{
	FStructProperty* Resolved = CastField<FStructProperty>(FindProperty(Object));
	if (Resolved == nullptr || Resolved->Struct != FVVector3::StaticStruct())
	{
		return false;
	}

	const FVVector3 SourceValue = VerseSpatialMath::FromFVector(NewValue);

	return VersePropertyAccessorsLocals::SetPropertyValueWithNotify(Object, Resolved, &SourceValue, ChangeType);
}

TOptional<int64> FVerseIntegerAccessor::Read(const UObject& Object) const
{
	const FInt64Property* Resolved = CastField<FInt64Property>(FindProperty(Object));
	if (Resolved == nullptr)
	{
		return {};
	}

	return Resolved->GetPropertyValue_InContainer(&Object);
}

bool FVerseIntegerAccessor::Write(UObject& Object, int64 NewValue, EPropertyChangeType::Type ChangeType) const
{
	FInt64Property* Resolved = CastField<FInt64Property>(FindProperty(Object));
	if (Resolved == nullptr)
	{
		return false;
	}

	return VersePropertyAccessorsLocals::SetPropertyValueWithNotify(Object, Resolved, &NewValue, ChangeType);
}

TOptional<bool> FVerseBoolAccessor::Read(const UObject& Object) const
{
	const FBoolProperty* Resolved = CastField<FBoolProperty>(FindProperty(Object));
	if (Resolved == nullptr)
	{
		return {};
	}

	return Resolved->GetPropertyValue_InContainer(&Object);
}

bool FVerseBoolAccessor::Write(UObject& Object, bool NewValue, EPropertyChangeType::Type ChangeType) const
{
	FBoolProperty* Resolved = CastField<FBoolProperty>(FindProperty(Object));
	if (Resolved == nullptr)
	{
		return false;
	}

	// Staged through a property-sized buffer, so a bitfield bool is encoded the way the property expects.
	TArray<uint8, TInlineAllocator<8>> SourceValue;
	SourceValue.SetNumZeroed(Resolved->GetElementSize());
	Resolved->SetPropertyValue(SourceValue.GetData(), NewValue);

	return VersePropertyAccessorsLocals::SetPropertyValueWithNotify(
		Object, Resolved, SourceValue.GetData(), ChangeType);
}

} // namespace UE::InteractiveVisualizers::Entity
