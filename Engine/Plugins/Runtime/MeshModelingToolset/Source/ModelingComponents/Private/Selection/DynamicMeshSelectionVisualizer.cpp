// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionVisualizer.h"

#include "Drawing/PreviewGeometryActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ToolSetupUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DynamicMeshSelectionVisualizer)


void UDynamicMeshSelectionVisualizer::Initialize(UWorld* World)
{
	if (PreviewGeometry != nullptr)
	{
		return;
	}

	PreviewGeometry = NewObject<UPreviewGeometry>(this);
	PreviewGeometry->CreateInWorld(World, FTransform::Identity);
}


void UDynamicMeshSelectionVisualizer::Shutdown()
{
	SetTargetMesh(nullptr);

	if (PreviewGeometry != nullptr)
	{
		RemoveAllSets();
		PreviewGeometry->Disconnect();
		PreviewGeometry = nullptr;
	}

	DirtyFlags = UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::None;
}


void UDynamicMeshSelectionVisualizer::SetEnabled(bool bEnabledIn)
{
	bEnabled = bEnabledIn;
	UpdatePresentedState();
}


void UDynamicMeshSelectionVisualizer::SetInActiveTransformation(bool bInActiveTransformationIn)
{
	bInActiveTransformation = bInActiveTransformationIn;
	UpdatePresentedState();
}


void UDynamicMeshSelectionVisualizer::UpdatePresentedState()
{
	if (PreviewGeometry != nullptr)
	{
		PreviewGeometry->SetAllVisible(IsPresented());
	}
}


void UDynamicMeshSelectionVisualizer::MarkDirty(UE::Geometry::EGeometrySelectionVisualizerDirtyFlags Flags)
{
	DirtyFlags |= Flags;
}


UE::Geometry::EGeometrySelectionVisualizerDirtyFlags UDynamicMeshSelectionVisualizer::GetDirtyFlags() const
{
	return IsPresented() ? DirtyFlags : UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::None;
}


void UDynamicMeshSelectionVisualizer::SetTargetMesh(UDynamicMesh* TargetMeshIn)
{
	if (UDynamicMesh* PreviousMesh = TargetMesh.Get())
	{
		PreviousMesh->OnMeshChanged().Remove(TargetMesh_OnMeshChangedHandle);
	}
	TargetMesh_OnMeshChangedHandle.Reset();

	TargetMesh = TargetMeshIn;
	if (TargetMeshIn != nullptr)
	{
		TargetMesh_OnMeshChangedHandle = TargetMeshIn->OnMeshChanged().AddUObject(
			this, &UDynamicMeshSelectionVisualizer::HandleMeshChanged);
	}
}


void UDynamicMeshSelectionVisualizer::HandleMeshChanged(UDynamicMesh* Mesh, FDynamicMeshChangeInfo ChangeInfo)
{
	MarkDirty(UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::All);
}


void UDynamicMeshSelectionVisualizer::SetStyle(const UE::Geometry::FGeometrySelectionVisualizerStyle& Style)
{
	UnselectedParams.Color = Style.Unselected.ToFColor(true);
	HoverOverSelectedParams.Color = Style.HoverOverSelected.ToFColor(true);
	HoverOverUnselectedParams.Color = Style.HoverOverUnselected.ToFColor(true);
	SelectedParams.Color = Style.Selected.ToFColor(true);
	SoftSelectedParams.Color = Style.SoftSelected.ToFColor(true);

	// on initial set up of Materials used for selection colors material (typically when entering modeling mode)
	if (UnselectedParams.SelectionFillColor == nullptr) // if one is null, they all will be
	{
		auto SetMaterial = [this] (FDynamicMeshElementSelectionParams& Params, const FLinearColor Color)
		{
			Params.SelectionFillColor =
				ToolSetupUtil::GetCustomTwoSidedDepthOffsetMaterial(this, Color, Params.DepthBias, Color.A);
		};

		SetMaterial(UnselectedParams, Style.Unselected);
		SetMaterial(HoverOverUnselectedParams, Style.HoverOverUnselected);
		SetMaterial(SelectedParams, Style.Selected);
		SetMaterial(SoftSelectedParams, Style.SoftSelected);

		// to avoid flickering, this version of GetCustomTwoSidedDeptOffsetMaterial (without opacity parameter) must be called for HoverOverSelected
		HoverOverSelectedParams.SelectionFillColor =
			ToolSetupUtil::GetCustomTwoSidedDepthOffsetMaterial(this, Style.HoverOverSelected, HoverOverSelectedParams.DepthBias);
	}
	// setting colors after initialization of Materials (typically using color customization in editor preferences)
	else
	{
		auto SetColorAndOpacity = [](const FDynamicMeshElementSelectionParams& Params, const FLinearColor Color)
		{
			Params.SelectionFillColor->SetScalarParameterValue("Opacity", Color.A); // no effect for HoverOverSelected
			Params.SelectionFillColor->SetVectorParameterValue("Color", Color);
		};

		SetColorAndOpacity(UnselectedParams, Style.Unselected);
		SetColorAndOpacity(HoverOverSelectedParams, Style.HoverOverSelected);
		SetColorAndOpacity(HoverOverUnselectedParams, Style.HoverOverUnselected);
		SetColorAndOpacity(SelectedParams, Style.Selected);
		SetColorAndOpacity(SoftSelectedParams, Style.SoftSelected);
	}

	if (PreviewGeometry == nullptr)
	{
		return;
	}

	// ensures that when color is changed in Editor Preferences, colors are immediately updated in the UI
	auto UpdateAllSetsColor = [this](const FDynamicMeshElementSelectionParams& Params)
	{
		UPointSetComponent* PointSet = PreviewGeometry->FindPointSet(Params.Identifiers[0]);
		ULineSetComponent* LineSet = PreviewGeometry->FindLineSet(Params.Identifiers[1]);
		UTriangleSetComponent* TriSet = PreviewGeometry->FindTriangleSet(Params.Identifiers[2]);
		if (PointSet) {	PointSet->SetAllPointsColor(Params.Color); }
		if (LineSet) { LineSet->SetAllLinesColor(Params.Color); }
		if (TriSet) { TriSet->SetAllTrianglesColor(Params.Color); }
	};

	UpdateAllSetsColor(UnselectedParams);
	UpdateAllSetsColor(HoverOverSelectedParams);
	UpdateAllSetsColor(HoverOverUnselectedParams);
	UpdateAllSetsColor(SelectedParams);
	UpdateAllSetsColor(SoftSelectedParams);
}


void UDynamicMeshSelectionVisualizer::SetSelectable(const UE::Geometry::FGeometrySelectionElements& Elements)
{
	CreateOrUpdateAllSets(Elements, UnselectedParams);

	DirtyFlags &= ~UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::Selectable;
}


void UDynamicMeshSelectionVisualizer::SetSelection(const UE::Geometry::FGeometrySelectionElements& Elements)
{
	CreateOrUpdateAllSets(Elements, SelectedParams);

	DirtyFlags &= ~UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::Selection;
}


void UDynamicMeshSelectionVisualizer::SetSoftSelection(const UE::Geometry::FGeometrySelectionElements& Elements)
{
	CreateOrUpdateAllSets(Elements, SoftSelectedParams);

	DirtyFlags &= ~UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::SoftSelection;
}


void UDynamicMeshSelectionVisualizer::SetHover(
	const UE::Geometry::FGeometrySelectionElements& OverSelected,
	const UE::Geometry::FGeometrySelectionElements& OverUnselected)
{
	RemoveSets(HoverOverSelectedParams.Identifiers);
	RemoveSets(HoverOverUnselectedParams.Identifiers);

	const bool bOverSelectedEmpty = OverSelected.Triangles.IsEmpty() && OverSelected.Segments.IsEmpty() && OverSelected.Points.IsEmpty();
	const bool bOverUnselectedEmpty = OverUnselected.Triangles.IsEmpty() && OverUnselected.Segments.IsEmpty() && OverUnselected.Points.IsEmpty();
	if (bOverSelectedEmpty == false || bOverUnselectedEmpty == false)
	{
		CreateOrUpdateAllSets(OverSelected, HoverOverSelectedParams);
		CreateOrUpdateAllSets(OverUnselected, HoverOverUnselectedParams);
	}

	DirtyFlags &= ~UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::Hover;
}


void UDynamicMeshSelectionVisualizer::RemoveAllSets() const
{
	if (!ensure(PreviewGeometry))
	{
		return;
	}
	PreviewGeometry->RemoveAllLineSets();
	PreviewGeometry->RemoveAllPointSets();
	PreviewGeometry->RemoveAllTriangleSets();
}


void UDynamicMeshSelectionVisualizer::RemoveSets(const TArrayView<const FString>& SetIdentifiers) const
{
	if (PreviewGeometry)
	{
		PreviewGeometry->RemoveLineSet(SetIdentifiers[1]);
		PreviewGeometry->RemovePointSet(SetIdentifiers[0]);
		PreviewGeometry->RemoveTriangleSet(SetIdentifiers[2]);
	}
}


void UDynamicMeshSelectionVisualizer::CreateOrUpdateAllSets(const UE::Geometry::FGeometrySelectionElements& Elements, const FDynamicMeshElementSelectionParams& SelectionParams) const
{
	if (PreviewGeometry == nullptr)
	{
		return;
	}

	PreviewGeometry->CreateOrUpdateLineSet(SelectionParams.Identifiers[1], Elements.Segments.Num(), [&](int32 j, TArray<FRenderableLine>& LinesOut)
	{
		const UE::Geometry::FSegment3d Seg = Elements.Segments[j];
		LinesOut.Add(FRenderableLine(Seg.StartPoint(), Seg.EndPoint(),  SelectionParams.Color,  SelectionParams.LineThickness, SelectionParams.DepthBias));
	}, 1);

	PreviewGeometry->CreateOrUpdateTriangleSet(SelectionParams.Identifiers[2], Elements.Triangles.Num(), [&](int32 k, TArray<FRenderableTriangle>& TrianglesOut)
	{
		const UE::Geometry::FTriangle3d Triangle = Elements.Triangles[k];
		const FVector3d Normal = Triangle.Normal();
		FRenderableTriangleVertex A(Triangle.V[0], FVector2D(0,0), Normal, SelectionParams.Color);
		FRenderableTriangleVertex B(Triangle.V[1], FVector2D(1,0), Normal, SelectionParams.Color);
		FRenderableTriangleVertex C(Triangle.V[2], FVector2D(1,1), Normal, SelectionParams.Color);
		TrianglesOut.Add(FRenderableTriangle(SelectionParams.SelectionFillColor, A, B, C));
	},1 );

	PreviewGeometry->CreateOrUpdatePointSet(SelectionParams.Identifiers[0], Elements.Points.Num(), [&](int32 k, TArray<FRenderablePoint>& PointsOut)
    {
	    const FVector3d Point = Elements.Points[k];
	    PointsOut.Add(FRenderablePoint(Point, SelectionParams.Color, SelectionParams.PointSize, SelectionParams.DepthBias));
    });
}
