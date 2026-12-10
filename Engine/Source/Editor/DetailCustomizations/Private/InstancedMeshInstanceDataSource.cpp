// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedMeshInstanceDataSource.h"

#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"

#define LOCTEXT_NAMESPACE "InstancedMeshInstanceDataSource"

namespace UE::Editor::InstancedMeshDetails::Private
{
	enum class ETransformColumnKind : uint8
	{
		Location,
		Rotation,
		Scale
	};

	struct FTransformColumn
	{
		FName Id;
		ETransformColumnKind Kind;
		int32 Axis;
	};

	/** One column per axis rather than a packed string, so a copied row stays usable as CSV. */
	const FTransformColumn TransformColumns[] =
	{
		{ FName("LocationX"), ETransformColumnKind::Location, 0 },
		{ FName("LocationY"), ETransformColumnKind::Location, 1 },
		{ FName("LocationZ"), ETransformColumnKind::Location, 2 },
		{ FName("RotationX"), ETransformColumnKind::Rotation, 0 },
		{ FName("RotationY"), ETransformColumnKind::Rotation, 1 },
		{ FName("RotationZ"), ETransformColumnKind::Rotation, 2 },
		{ FName("ScaleX"), ETransformColumnKind::Scale, 0 },
		{ FName("ScaleY"), ETransformColumnKind::Scale, 1 },
		{ FName("ScaleZ"), ETransformColumnKind::Scale, 2 }
	};

	/** Custom data columns carry the float index as the name number, so no lookup table is needed to decode them. */
	const FName CustomDataColumnBaseName("CustomData");

	const FName AnimationColumnId("Animation");

	FText GetTransformColumnLabel(const FTransformColumn& InColumn)
	{
		static const FText AxisNames[3] = { INVTEXT("X"), INVTEXT("Y"), INVTEXT("Z") };

		switch (InColumn.Kind)
		{
		case ETransformColumnKind::Location:
			return FText::Format(LOCTEXT("LocationColumnFmt", "Location {0}"), AxisNames[InColumn.Axis]);

		case ETransformColumnKind::Rotation:
			return FText::Format(LOCTEXT("RotationColumnFmt", "Rotation {0}"), AxisNames[InColumn.Axis]);

		default:
			return FText::Format(LOCTEXT("ScaleColumnFmt", "Scale {0}"), AxisNames[InColumn.Axis]);
		}
	}

	double GetTransformAxisValue(const FTransform& InTransform, const FTransformColumn& InColumn)
	{
		switch (InColumn.Kind)
		{
		case ETransformColumnKind::Location:
			return InTransform.GetLocation()[InColumn.Axis];

		case ETransformColumnKind::Rotation:
		{
			// Ordered to match how the details panel presents rotation, which is X=Roll, Y=Pitch, Z=Yaw.
			const FRotator Rotator = InTransform.Rotator();
			const double RotationAxes[3] = { Rotator.Roll, Rotator.Pitch, Rotator.Yaw };
			return RotationAxes[InColumn.Axis];
		}

		default:
			return InTransform.GetScale3D()[InColumn.Axis];
		}
	}

	FString FormatInstanceValue(double InValue)
	{
		return FString::Printf(TEXT("%.3f"), InValue);
	}
}

uint32 FInstancedMeshInstanceDataSource::GetColumnsVersion() const
{
	return static_cast<uint32>(GetNumCustomDataFloats());
}

void FInstancedMeshInstanceDataSource::GetColumns(TArray<FVirtualArrayColumn>& OutColumns) const
{
	using namespace UE::Editor::InstancedMeshDetails::Private;

	for (const FTransformColumn& TransformColumn : TransformColumns)
	{
		// Location is what users look for first. The rest stays one click away in the column menu.
		const bool bVisibleByDefault = (TransformColumn.Kind == ETransformColumnKind::Location);
		OutColumns.Add({ TransformColumn.Id, GetTransformColumnLabel(TransformColumn), bVisibleByDefault });
	}

	GetComponentColumns(OutColumns);

	const int32 NumCustomDataFloats = GetNumCustomDataFloats();
	for (int32 CustomDataIndex = 0; CustomDataIndex < NumCustomDataFloats; ++CustomDataIndex)
	{
		OutColumns.Add({
			FName(CustomDataColumnBaseName, NAME_EXTERNAL_TO_INTERNAL(CustomDataIndex)),
			FText::Format(LOCTEXT("CustomDataColumnFmt", "Custom Data {0}"), FText::AsNumber(CustomDataIndex)),
			/*bVisibleByDefault*/false });
	}
}

FText FInstancedMeshInstanceDataSource::GetCellText(int32 RowIndex, FName ColumnId) const
{
	return FText::FromString(GetInstanceCellText(RowIndex, ColumnId));
}

FString FInstancedMeshInstanceDataSource::GetCellCopyText(int32 RowIndex, FName ColumnId) const
{
	return GetInstanceCellText(RowIndex, ColumnId);
}

FString FInstancedMeshInstanceDataSource::GetInstanceCellText(int32 InstanceIndex, FName ColumnId) const
{
	using namespace UE::Editor::InstancedMeshDetails::Private;

	for (const FTransformColumn& TransformColumn : TransformColumns)
	{
		if (TransformColumn.Id == ColumnId)
		{
			const TOptional<FTransform> Transform = GetInstanceTransform(InstanceIndex);
			return Transform.IsSet() ? FormatInstanceValue(GetTransformAxisValue(Transform.GetValue(), TransformColumn)) : FString();
		}
	}

	if (ColumnId.IsEqual(CustomDataColumnBaseName, ENameCase::IgnoreCase, /*bCompareNumber*/false))
	{
		// Columns can outlive a drop in the float count until the view rebuilds them, and a stale column would
		// otherwise index into the floats of the next instance.
		const int32 CustomDataIndex = NAME_INTERNAL_TO_EXTERNAL(ColumnId.GetNumber());
		if (CustomDataIndex < 0 || CustomDataIndex >= GetNumCustomDataFloats())
		{
			return FString();
		}

		const TOptional<float> CustomDataValue = GetCustomDataValue(InstanceIndex, CustomDataIndex);
		return CustomDataValue.IsSet() ? FormatInstanceValue(CustomDataValue.GetValue()) : FString();
	}

	return GetComponentCellText(InstanceIndex, ColumnId).Get(FString());
}

FInstancedStaticMeshInstanceDataSource::FInstancedStaticMeshInstanceDataSource(UInstancedStaticMeshComponent* InComponent)
	: Component(InComponent)
{
}

int32 FInstancedStaticMeshInstanceDataSource::GetNumRows() const
{
	return Component.IsValid() ? Component->PerInstanceSMData.Num() : 0;
}

TOptional<FTransform> FInstancedStaticMeshInstanceDataSource::GetInstanceTransform(int32 InstanceIndex) const
{
	if (Component.IsValid() && Component->PerInstanceSMData.IsValidIndex(InstanceIndex))
	{
		return FTransform(Component->PerInstanceSMData[InstanceIndex].Transform);
	}

	return TOptional<FTransform>();
}

int32 FInstancedStaticMeshInstanceDataSource::GetNumCustomDataFloats() const
{
	return Component.IsValid() ? Component->NumCustomDataFloats : 0;
}

TOptional<float> FInstancedStaticMeshInstanceDataSource::GetCustomDataValue(int32 InstanceIndex, int32 CustomDataIndex) const
{
	if (Component.IsValid())
	{
		const int32 FlatIndex = (InstanceIndex * Component->NumCustomDataFloats) + CustomDataIndex;
		if (Component->PerInstanceSMCustomData.IsValidIndex(FlatIndex))
		{
			return Component->PerInstanceSMCustomData[FlatIndex];
		}
	}

	return TOptional<float>();
}

FInstancedSkinnedMeshInstanceDataSource::FInstancedSkinnedMeshInstanceDataSource(UInstancedSkinnedMeshComponent* InComponent)
	: Component(InComponent)
{
}

int32 FInstancedSkinnedMeshInstanceDataSource::GetNumRows() const
{
	return Component.IsValid() ? Component->GetInstanceData().Num() : 0;
}

TOptional<FTransform> FInstancedSkinnedMeshInstanceDataSource::GetInstanceTransform(int32 InstanceIndex) const
{
	if (Component.IsValid() && Component->GetInstanceData().IsValidIndex(InstanceIndex))
	{
		return FTransform(Component->GetInstanceData()[InstanceIndex].Transform);
	}

	return TOptional<FTransform>();
}

int32 FInstancedSkinnedMeshInstanceDataSource::GetNumCustomDataFloats() const
{
	return Component.IsValid() ? Component->GetNumCustomDataFloats() : 0;
}

TOptional<float> FInstancedSkinnedMeshInstanceDataSource::GetCustomDataValue(int32 InstanceIndex, int32 CustomDataIndex) const
{
	if (Component.IsValid())
	{
		const int32 FlatIndex = (InstanceIndex * Component->GetNumCustomDataFloats()) + CustomDataIndex;
		const TArray<float>& CustomData = Component->GetInstanceCustomData();
		if (CustomData.IsValidIndex(FlatIndex))
		{
			return CustomData[FlatIndex];
		}
	}

	return TOptional<float>();
}

void FInstancedSkinnedMeshInstanceDataSource::GetComponentColumns(TArray<FVirtualArrayColumn>& OutColumns) const
{
	using namespace UE::Editor::InstancedMeshDetails::Private;

	OutColumns.Add({ AnimationColumnId, LOCTEXT("AnimationColumn", "Animation") });
}

TOptional<FString> FInstancedSkinnedMeshInstanceDataSource::GetComponentCellText(int32 InstanceIndex, FName ColumnId) const
{
	using namespace UE::Editor::InstancedMeshDetails::Private;

	if (ColumnId != AnimationColumnId)
	{
		return TOptional<FString>();
	}

	if (Component.IsValid() && Component->GetInstanceData().IsValidIndex(InstanceIndex))
	{
		return FString::FromInt(Component->GetInstanceData()[InstanceIndex].AnimationIndex);
	}

	return FString();
}

#undef LOCTEXT_NAMESPACE
