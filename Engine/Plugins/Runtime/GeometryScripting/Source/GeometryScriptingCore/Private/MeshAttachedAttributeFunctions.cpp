// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryScript/MeshAttachedAttributeFunctions.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshAttachedAttributeFunctions)

#define LOCTEXT_NAMESPACE "UGeometryScriptLibrary_MeshAttachedAttributeFunctions"


namespace UE::MeshAttachedAttributeFunctionLocals
{
	using namespace UE::Geometry;

	const FDynamicMeshAttributeBase* FindAttribute(const FDynamicMesh3& Mesh, FName AttributeName)
	{
		return Mesh.HasAttributes() ? Mesh.Attributes()->FindUserAttribute(AttributeName) : nullptr;
	}

	bool IsElement(const FDynamicMesh3& Mesh, EDynamicAttributeElement Element, int32 ElementID)
	{
		return Element == EDynamicAttributeElement::Vertex ? Mesh.IsVertex(ElementID) : Mesh.IsTriangle(ElementID);
	}

	int32 GetMaxElementID(const FDynamicMesh3& Mesh, EDynamicAttributeElement Element)
	{
		return Element == EDynamicAttributeElement::Vertex ? Mesh.MaxVertexID() : Mesh.MaxTriangleID();
	}

	int32 GetElementCount(const FDynamicMesh3& Mesh, EDynamicAttributeElement Element)
	{
		return Element == EDynamicAttributeElement::Vertex ? Mesh.VertexCount() : Mesh.TriangleCount();
	}

	bool IsElementCompact(const FDynamicMesh3& Mesh, EDynamicAttributeElement Element)
	{
		return Element == EDynamicAttributeElement::Vertex ? Mesh.IsCompactV() : Mesh.IsCompactT();
	}

	EGeometryScriptAttributeDataType ToScriptDataType(EDynamicAttributeValueType ValueType)
	{
		switch (ValueType)
		{
		case EDynamicAttributeValueType::Bool:
			return EGeometryScriptAttributeDataType::Bool;
		case EDynamicAttributeValueType::Int32:
			return EGeometryScriptAttributeDataType::Int32;
		case EDynamicAttributeValueType::Double:
			return EGeometryScriptAttributeDataType::Double;
		default:
			return EGeometryScriptAttributeDataType::Float;
		}
	}

	template<typename AttribValueType>
	AttribValueType FromDouble(double Value)
	{
		if constexpr (std::is_same_v<AttribValueType, int32>)
		{
			return FMath::IsNaN(Value) ? 0 : static_cast<int32>(FMath::Clamp(Value, static_cast<double>(MIN_int32), static_cast<double>(MAX_int32)));
		}
		else
		{
			return static_cast<AttribValueType>(Value);
		}
	}

	// @return the named attribute, or nullptr after reporting an error
	const FDynamicMeshAttributeBase* FindValueAttribute(const FDynamicMesh3& Mesh, FName AttributeName,
		EGeometryScriptAttachedAttributeValuesOutcome& OutOutcome, const FText& FunctionName, UGeometryScriptDebug* Debug)
	{
		const FDynamicMeshAttributeBase* Attribute = FindAttribute(Mesh, AttributeName);
		if (!Attribute)
		{
			OutOutcome = EGeometryScriptAttachedAttributeValuesOutcome::NotFound;
			AppendError(Debug, EGeometryScriptErrorType::InvalidInputs,
				FText::Format(LOCTEXT("AttributeNotFound", "{0}: No attached attribute named '{1}'"), FunctionName, FText::FromName(AttributeName)));
		}
		return Attribute;
	}

	// @return whether ComponentIndex is -1 or a component index for the attribute, otherwise reports an error
	bool IsValidComponentIndex(int32 ComponentIndex, int32 Dimension, FName AttributeName,
		EGeometryScriptAttachedAttributeValuesOutcome& OutOutcome, const FText& FunctionName, UGeometryScriptDebug* Debug)
	{
		if (ComponentIndex < INDEX_NONE || ComponentIndex >= Dimension)
		{
			OutOutcome = EGeometryScriptAttachedAttributeValuesOutcome::ComponentIndexOutOfRange;
			AppendError(Debug, EGeometryScriptErrorType::InvalidInputs,
				FText::Format(LOCTEXT("ComponentIndexOutOfRange", "{0}: ComponentIndex {1} is out of range for attached attribute '{2}' with {3} values per element"),
					FunctionName, ComponentIndex, FText::FromName(AttributeName), Dimension));
			return false;
		}
		return true;
	}
}


const UDynamicMesh* UGeometryScriptLibrary_MeshAttachedAttributeFunctions::GetAttachedAttributeInfo(
	const UDynamicMesh* TargetMesh,
	FName AttributeName,
	EGeometryScriptAttributeElementType& ElementType,
	EGeometryScriptAttributeDataType& DataType,
	int32& Dimension,
	EGeometryScriptSearchOutcomePins& Outcome)
{
	using namespace UE::Geometry;
	using namespace UE::MeshAttachedAttributeFunctionLocals;

	ElementType = EGeometryScriptAttributeElementType::Vertex;
	DataType = EGeometryScriptAttributeDataType::Float;
	Dimension = 0;
	Outcome = EGeometryScriptSearchOutcomePins::NotFound;
	if (TargetMesh)
	{
		TargetMesh->ProcessMesh([AttributeName, &ElementType, &DataType, &Dimension, &Outcome](const FDynamicMesh3& Mesh)
		{
			if (const FDynamicMeshAttributeBase* Attribute = FindAttribute(Mesh, AttributeName))
			{
				const FDynamicAttributeValueLayout Layout = Attribute->GetValueLayout();
				ElementType = Layout.Element == EDynamicAttributeElement::Triangle ? EGeometryScriptAttributeElementType::Triangle : EGeometryScriptAttributeElementType::Vertex;
				DataType = ToScriptDataType(Layout.ValueType);
				Dimension = Layout.Dimension;
				Outcome = EGeometryScriptSearchOutcomePins::Found;
			}
		});
	}
	return TargetMesh;
}

const UDynamicMesh* UGeometryScriptLibrary_MeshAttachedAttributeFunctions::GetAttachedAttributeValues(
	const UDynamicMesh* TargetMesh, FName AttributeName, FGeometryScriptScalarList& Values, int32& Dimension,
	EGeometryScriptAttachedAttributeValuesOutcome& Outcome, bool bSkipGaps, bool& bHasElementIDGaps, int32 ComponentIndex, UGeometryScriptDebug* Debug)
{
	using namespace UE::Geometry;
	using namespace UE::MeshAttachedAttributeFunctionLocals;

	Values.Reset();
	Dimension = 0;
	bHasElementIDGaps = false;
	if (!TargetMesh)
	{
		Outcome = EGeometryScriptAttachedAttributeValuesOutcome::NotFound;
		AppendError(Debug, EGeometryScriptErrorType::InvalidInputs, LOCTEXT("GetAttachedAttributeValues_NullMesh", "GetAttachedAttributeValues: TargetMesh is Null"));
		return TargetMesh;
	}

	const FText FunctionName = INVTEXT("GetAttachedAttributeValues");
	Outcome = EGeometryScriptAttachedAttributeValuesOutcome::Success;
	TArray<double>& OutValues = *Values.List;
	TargetMesh->ProcessMesh([AttributeName, ComponentIndex, bSkipGaps, &OutValues, &Dimension, &bHasElementIDGaps, &Outcome, &FunctionName, Debug](const FDynamicMesh3& Mesh)
	{
		const FDynamicMeshAttributeBase* Attribute = FindValueAttribute(Mesh, AttributeName, Outcome, FunctionName, Debug);
		if (!Attribute)
		{
			return;
		}
		const FDynamicAttributeValueLayout Layout = Attribute->GetValueLayout();
		Dimension = Layout.Dimension;
		if (!IsValidComponentIndex(ComponentIndex, Layout.Dimension, AttributeName, Outcome, FunctionName, Debug))
		{
			return;
		}

		const int32 MaxElementID = GetMaxElementID(Mesh, Layout.Element);
		const int32 FirstComponent = ComponentIndex == INDEX_NONE ? 0 : ComponentIndex;
		const int32 NumComponents = ComponentIndex == INDEX_NONE ? Layout.Dimension : 1;
		OutValues.Reserve((bSkipGaps ? GetElementCount(Mesh, Layout.Element) : MaxElementID) * NumComponents);
		VisitDynamicAttributeValueLayout(Layout,
			[&Mesh, Attribute, Element = Layout.Element, MaxElementID, FirstComponent, NumComponents, bSkipGaps, &OutValues]<typename AttribValueType, int32 AttribDimension>()
		{
			AttribValueType Data[AttribDimension];
			for (int32 ElementID = 0; ElementID < MaxElementID; ++ElementID)
			{
				if (IsElement(Mesh, Element, ElementID))
				{
					Attribute->CopyOut(ElementID, Data, static_cast<int32>(sizeof(Data)));
					for (int32 Component = FirstComponent; Component < FirstComponent + NumComponents; ++Component)
					{
						OutValues.Add(static_cast<double>(Data[Component]));
					}
				}
				else if (!bSkipGaps)
				{
					OutValues.AddZeroed(NumComponents);
				}
			}
		});
		bHasElementIDGaps = !bSkipGaps && !IsElementCompact(Mesh, Layout.Element);
	});
	return TargetMesh;
}

UDynamicMesh* UGeometryScriptLibrary_MeshAttachedAttributeFunctions::SetAttachedAttributeValues(
	UDynamicMesh* TargetMesh, FName AttributeName, FGeometryScriptScalarList Values,
	EGeometryScriptAttachedAttributeValuesOutcome& Outcome, bool bSkipGaps, int32 ComponentIndex, UGeometryScriptDebug* Debug)
{
	using namespace UE::Geometry;
	using namespace UE::MeshAttachedAttributeFunctionLocals;

	if (!TargetMesh)
	{
		Outcome = EGeometryScriptAttachedAttributeValuesOutcome::NotFound;
		AppendError(Debug, EGeometryScriptErrorType::InvalidInputs, LOCTEXT("SetAttachedAttributeValues_NullMesh", "SetAttachedAttributeValues: TargetMesh is Null"));
		return TargetMesh;
	}

	// An unset list has no values
	const TConstArrayView<double> ValuesView = Values.List.IsValid() ? TConstArrayView<double>(*Values.List) : TConstArrayView<double>();

	// Validate with read-only access first
	const FText FunctionName = INVTEXT("SetAttachedAttributeValues");
	Outcome = EGeometryScriptAttachedAttributeValuesOutcome::Success;
	TargetMesh->ProcessMesh([AttributeName, ComponentIndex, bSkipGaps, ValuesView, &Outcome, &FunctionName, Debug](const FDynamicMesh3& Mesh)
	{
		const FDynamicMeshAttributeBase* Attribute = FindValueAttribute(Mesh, AttributeName, Outcome, FunctionName, Debug);
		if (!Attribute)
		{
			return;
		}
		const FDynamicAttributeValueLayout Layout = Attribute->GetValueLayout();
		if (!IsValidComponentIndex(ComponentIndex, Layout.Dimension, AttributeName, Outcome, FunctionName, Debug))
		{
			return;
		}
		const int32 NumElements = bSkipGaps ? GetElementCount(Mesh, Layout.Element) : GetMaxElementID(Mesh, Layout.Element);
		const int32 NumComponents = ComponentIndex == INDEX_NONE ? Layout.Dimension : 1;
		if (ValuesView.Num() != NumElements * NumComponents)
		{
			Outcome = EGeometryScriptAttachedAttributeValuesOutcome::ListSizeMismatch;
			AppendError(Debug, EGeometryScriptErrorType::InvalidInputs,
				LOCTEXT("SetAttachedAttributeValues_WrongSize", "SetAttachedAttributeValues: Values list size does not match the Target Mesh"));
		}
	});
	if (Outcome != EGeometryScriptAttachedAttributeValuesOutcome::Success)
	{
		return TargetMesh;
	}

	TargetMesh->EditMesh([AttributeName, ComponentIndex, bSkipGaps, ValuesView](FDynamicMesh3& Mesh)
	{
		FDynamicMeshAttributeBase* Attribute = Mesh.Attributes()->FindUserAttribute(AttributeName);
		const FDynamicAttributeValueLayout Layout = Attribute->GetValueLayout();
		const int32 MaxElementID = GetMaxElementID(Mesh, Layout.Element);
		const int32 FirstComponent = ComponentIndex == INDEX_NONE ? 0 : ComponentIndex;
		const int32 NumComponents = ComponentIndex == INDEX_NONE ? Layout.Dimension : 1;
		VisitDynamicAttributeValueLayout(Layout,
			[&Mesh, Attribute, Element = Layout.Element, MaxElementID, FirstComponent, NumComponents, bSkipGaps, ValuesView]<typename AttribValueType, int32 AttribDimension>()
		{
			AttribValueType Data[AttribDimension];
			int32 ValueIndex = 0;
			for (int32 ElementID = 0; ElementID < MaxElementID; ++ElementID)
			{
				if (IsElement(Mesh, Element, ElementID))
				{
					Attribute->CopyOut(ElementID, Data, static_cast<int32>(sizeof(Data)));
					const int32 FirstValue = (bSkipGaps ? ValueIndex++ : ElementID) * NumComponents;
					for (int32 Component = 0; Component < NumComponents; ++Component)
					{
						Data[FirstComponent + Component] = FromDouble<AttribValueType>(ValuesView[FirstValue + Component]);
					}
					Attribute->CopyIn(ElementID, Data, static_cast<int32>(sizeof(Data)));
				}
			}
		});
	}, EDynamicMeshChangeType::AttributeEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
	return TargetMesh;
}


#undef LOCTEXT_NAMESPACE
