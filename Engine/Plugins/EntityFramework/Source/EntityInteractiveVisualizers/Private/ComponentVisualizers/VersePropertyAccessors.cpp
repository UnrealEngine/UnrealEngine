// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/VersePropertyAccessors.h"

#include "EditChangeInfoUtil.h"
#include "SpatialMath/Vector3.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/PropertyOptional.h"
#include "VerseVM/VVMNames.h"

namespace UE::InteractiveVisualizers::Entity
{

namespace VersePropertyAccessorsLocals
{
	/** SourceValue must be a complete value of Property's own layout, which for an optional carries its set flag. */
	bool SetPropertyValueWithNotify(UObject& Object, FProperty* Property, const void* SourceValue, EPropertyChangeType::Type ChangeType)
	{
		// Overridable serialization propagates by reinstantiation instead. The details panel and
		// UObject::PropagatePostEditChange gate on this; PropertyAccessUtil does not, so the caller must.
		TArray<void*> InheritingInstanceContainers;
		if (Object.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject)
			&& !FOverridableManager::Get().IsEnabled(&Object))
		{
			PropertyAccessUtil::GetArchetypeInstancesInheritingPropertyValue_AsContainerData(
				Property,
				&Object,
				InheritingInstanceContainers);
		}

		// PreEditChange carries no change type; entities read it here to skip drag-time teardown.
		const bool bInteractive = (ChangeType & EPropertyChangeType::Interactive) != 0;
		UE::Editor::EditChangeInfoUtil::FScopedChangeRow ChangeRow(bInteractive ? &Object : nullptr);
		if (bInteractive)
		{
			UE::Editor::EditChangeInfoUtil::SetChangeType(ChangeRow, ChangeType);
		}

		// A commit repeats the last drag value; it must still notify so the deferred reinitialization runs.
		const EPropertyAccessChangeNotifyMode NotifyMode = bInteractive ? EPropertyAccessChangeNotifyMode::Default : EPropertyAccessChangeNotifyMode::Always;

		const EPropertyAccessResultFlags Result = PropertyAccessUtil::SetPropertyValue_InContainer(
			Property,
			&Object,
			InheritingInstanceContainers,
			Property,
			SourceValue,
			INDEX_NONE,
			PropertyAccessUtil::EditorReadOnlyFlags,
			PropertyAccessUtil::IsObjectTemplate(&Object),
			[Property, &Object, NotifyMode, ChangeType]()
			{
				// Built by hand because SetPropertyValue_Object hard-codes ValueSet.
				return PropertyAccessUtil::BuildBasicChangeNotify(
					Property, &Object, NotifyMode, ChangeType);
			});

		return Result == EPropertyAccessResultFlags::Success;
	}

	/** One resolved verse property. ValueProperty describes the value whether or not it was declared `?t`. */
	struct FResolvedProperty
	{
		/** Null when the class carries no such property, or carries one of another type. */
		FProperty* ValueProperty = nullptr;

		/** Null for a plain declaration. Set for a `?t`, whose value shares the optional's own address. */
		FOptionalProperty* OptionalProperty = nullptr;

		/** What PropertyAccessUtil is handed, which is the optional rather than its value when there is one. */
		FProperty* GetOutermostProperty() const
		{
			return OptionalProperty != nullptr ? static_cast<FProperty*>(OptionalProperty) : ValueProperty;
		}
	};

	/** Unwraps a `?t` declaration's optional, so an accessor resolves one way whichever form was declared. */
	FResolvedProperty ResolveProperty(FProperty* Found, bool (*IsExpectedValue)(const FProperty&))
	{
		if (FOptionalProperty* AsOptional = CastField<FOptionalProperty>(Found))
		{
			FProperty* ValueProperty = AsOptional->GetValueProperty();

			return IsExpectedValue(*ValueProperty)
				? FResolvedProperty{ .ValueProperty = ValueProperty, .OptionalProperty = AsOptional }
				: FResolvedProperty();
		}

		if (Found == nullptr || !IsExpectedValue(*Found))
		{
			return FResolvedProperty();
		}

		return FResolvedProperty{ .ValueProperty = Found };
	}

	/** Address of the value to read. Null when there is no such property, or an optional holds nothing. */
	const void* FindValueForRead(const FResolvedProperty& Resolved, const UObject& Object)
	{
		if (Resolved.ValueProperty == nullptr)
		{
			return nullptr;
		}

		const void* Data = Resolved.GetOutermostProperty()->ContainerPtrToValuePtr<void>(&Object);

		// An optional's value shares its address, so being set is the only thing left to consult.
		return Resolved.OptionalProperty != nullptr
			? Resolved.OptionalProperty->GetValuePointerForReadIfSet(Data)
			: Data;
	}

	/**
	 * FOptionalProperty is defined to describe a TOptional<TValue>. The writes below build their wrapper on
	 * the stack on that basis alone, so it is asserted rather than assumed.
	 */
	template <typename TValue>
	bool EnsureTOptionalLayout(const FOptionalProperty& OptionalProperty)
	{
		return ensureMsgf(OptionalProperty.GetSize() == sizeof(TOptional<TValue>)
				&& OptionalProperty.GetMinAlignment() == alignof(TOptional<TValue>),
			TEXT("%s is not laid out as the TOptional being written, so writing it would corrupt the value."),
			*OptionalProperty.GetFullName());
	}

	/** Writes the TOptional a `?t` declaration generates, holding NewValue. */
	template <typename TValue>
	bool WriteOptionalValue(UObject& Object, FOptionalProperty& OptionalProperty, const TValue& NewValue, EPropertyChangeType::Type ChangeType)
	{
		if (!EnsureTOptionalLayout<TValue>(OptionalProperty))
		{
			return false;
		}

		// Always written set, because a handle drives the value rather than whether the value is there at all.
		const TOptional<TValue> SourceValue(NewValue);

		return SetPropertyValueWithNotify(Object, &OptionalProperty, &SourceValue, ChangeType);
	}

	/** Writes a `?t` back to holding nothing, which is how an override is taken off. */
	template <typename TValue>
	bool ClearOptionalValue(UObject& Object, FOptionalProperty& OptionalProperty, EPropertyChangeType::Type ChangeType)
	{
		if (!EnsureTOptionalLayout<TValue>(OptionalProperty))
		{
			return false;
		}

		const TOptional<TValue> SourceValue;

		return SetPropertyValueWithNotify(Object, &OptionalProperty, &SourceValue, ChangeType);
	}

	bool IsDoubleProperty(const FProperty& Property)
	{
		return Property.IsA<FDoubleProperty>();
	}

	bool IsVVector3Property(const FProperty& Property)
	{
		const FStructProperty* AsStruct = CastField<FStructProperty>(&Property);
		return AsStruct != nullptr && AsStruct->Struct == FVVector3::StaticStruct();
	}

	bool IsInt64Property(const FProperty& Property)
	{
		return Property.IsA<FInt64Property>();
	}

	bool IsBoolProperty(const FProperty& Property)
	{
		return Property.IsA<FBoolProperty>();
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

bool FVerseScalarAccessor::IsResolved(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	return ResolveProperty(FindProperty(Object), &IsDoubleProperty).ValueProperty != nullptr;
}

TOptional<double> FVerseScalarAccessor::Read(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsDoubleProperty);

	const void* ValueData = FindValueForRead(Resolved, Object);
	if (ValueData == nullptr)
	{
		return {};
	}

	return CastFieldChecked<FDoubleProperty>(Resolved.ValueProperty)->GetPropertyValue(ValueData);
}

bool FVerseScalarAccessor::Write(UObject& Object, double NewValue, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsDoubleProperty);
	if (Resolved.ValueProperty == nullptr)
	{
		return false;
	}

	if (Resolved.OptionalProperty != nullptr)
	{
		return WriteOptionalValue(Object, *Resolved.OptionalProperty, NewValue, ChangeType);
	}

	return SetPropertyValueWithNotify(Object, Resolved.ValueProperty, &NewValue, ChangeType);
}

bool FVerseScalarAccessor::Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsDoubleProperty);
	if (Resolved.OptionalProperty == nullptr)
	{
		return false;
	}

	return ClearOptionalValue<double>(Object, *Resolved.OptionalProperty, ChangeType);
}

FVerseVectorAccessor::FVerseVectorAccessor(FStringView VersePropertyName, EVerseVectorConvention InConvention)
	: FVersePropertyAccessor(VersePropertyName)
	, Convention(InConvention)
{
}

TOptional<FVector> FVerseVectorAccessor::Read(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	// A different field class means the verse declaration has moved on, so report nothing.
	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsVVector3Property);

	const void* ValueData = FindValueForRead(Resolved, Object);
	if (ValueData == nullptr)
	{
		return {};
	}

	const FVVector3& Value = *static_cast<const FVVector3*>(ValueData);
	return (Convention == EVerseVectorConvention::Axis) ? VerseSpatialMath::ToAxisFVector(Value) : VerseSpatialMath::ToFVector(Value);
}

bool FVerseVectorAccessor::IsResolved(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	return ResolveProperty(FindProperty(Object), &IsVVector3Property).ValueProperty != nullptr;
}

bool FVerseVectorAccessor::Write(UObject& Object, const FVector& NewValue, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsVVector3Property);
	if (Resolved.ValueProperty == nullptr)
	{
		return false;
	}

	const FVVector3 SourceValue = (Convention == EVerseVectorConvention::Axis) ? VerseSpatialMath::FromAxisFVector(NewValue) : VerseSpatialMath::FromFVector(NewValue);

	if (Resolved.OptionalProperty != nullptr)
	{
		return WriteOptionalValue(Object, *Resolved.OptionalProperty, SourceValue, ChangeType);
	}

	return SetPropertyValueWithNotify(Object, Resolved.ValueProperty, &SourceValue, ChangeType);
}

bool FVerseVectorAccessor::Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsVVector3Property);
	if (Resolved.OptionalProperty == nullptr)
	{
		return false;
	}

	return ClearOptionalValue<FVVector3>(Object, *Resolved.OptionalProperty, ChangeType);
}

TOptional<int64> FVerseIntegerAccessor::Read(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsInt64Property);

	const void* ValueData = FindValueForRead(Resolved, Object);
	if (ValueData == nullptr)
	{
		return {};
	}

	return CastFieldChecked<FInt64Property>(Resolved.ValueProperty)->GetPropertyValue(ValueData);
}

bool FVerseIntegerAccessor::IsResolved(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	return ResolveProperty(FindProperty(Object), &IsInt64Property).ValueProperty != nullptr;
}

bool FVerseIntegerAccessor::Write(UObject& Object, int64 NewValue, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsInt64Property);
	if (Resolved.ValueProperty == nullptr)
	{
		return false;
	}

	if (Resolved.OptionalProperty != nullptr)
	{
		return WriteOptionalValue(Object, *Resolved.OptionalProperty, NewValue, ChangeType);
	}

	return SetPropertyValueWithNotify(Object, Resolved.ValueProperty, &NewValue, ChangeType);
}

bool FVerseIntegerAccessor::Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsInt64Property);
	if (Resolved.OptionalProperty == nullptr)
	{
		return false;
	}

	return ClearOptionalValue<int64>(Object, *Resolved.OptionalProperty, ChangeType);
}

TOptional<bool> FVerseBoolAccessor::Read(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsBoolProperty);

	const void* ValueData = FindValueForRead(Resolved, Object);
	if (ValueData == nullptr)
	{
		return {};
	}

	return CastFieldChecked<FBoolProperty>(Resolved.ValueProperty)->GetPropertyValue(ValueData);
}

bool FVerseBoolAccessor::IsResolved(const UObject& Object) const
{
	using namespace VersePropertyAccessorsLocals;

	return ResolveProperty(FindProperty(Object), &IsBoolProperty).ValueProperty != nullptr;
}

bool FVerseBoolAccessor::Write(UObject& Object, bool NewValue, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsBoolProperty);
	if (Resolved.ValueProperty == nullptr)
	{
		return false;
	}

	if (Resolved.OptionalProperty != nullptr)
	{
		// A `?logic` wraps a real bool, so only the plain form can be the bitfield staged below.
		return WriteOptionalValue(Object, *Resolved.OptionalProperty, NewValue, ChangeType);
	}

	// Staged through a property-sized buffer, so a bitfield bool is encoded the way the property expects.
	TArray<uint8, TInlineAllocator<8>> SourceValue;
	SourceValue.SetNumZeroed(Resolved.ValueProperty->GetElementSize());
	CastFieldChecked<FBoolProperty>(Resolved.ValueProperty)->SetPropertyValue(SourceValue.GetData(), NewValue);

	return SetPropertyValueWithNotify(Object, Resolved.ValueProperty, SourceValue.GetData(), ChangeType);
}

bool FVerseBoolAccessor::Clear(UObject& Object, EPropertyChangeType::Type ChangeType) const
{
	using namespace VersePropertyAccessorsLocals;

	const FResolvedProperty Resolved = ResolveProperty(FindProperty(Object), &IsBoolProperty);
	if (Resolved.OptionalProperty == nullptr)
	{
		return false;
	}

	return ClearOptionalValue<bool>(Object, *Resolved.OptionalProperty, ChangeType);
}

} // namespace UE::InteractiveVisualizers::Entity
