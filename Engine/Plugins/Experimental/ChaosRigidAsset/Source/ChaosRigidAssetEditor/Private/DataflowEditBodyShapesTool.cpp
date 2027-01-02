// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowEditBodyShapesTool.h"

#include "BoxTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextObjectStore.h"
#include "Drawing/PreviewGeometryActor.h"
#include "Drawing/TriangleSetComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Physics/ComponentCollisionUtil.h"
#include "ToolSetupUtil.h"
#include "Dataflow/DataflowContextObject.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowNodeParameters.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "Dataflow/DataflowRenderingViewMode.h"
#include "EditBodyShapesNode.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "InteractiveToolManager.h"
#include "PhysicsAssetDataflowState.h"
#include "Physics/PhysicsDataCollection.h"
#include "PhysicsEngine/BoxElem.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PhysicsEngine/SphereElem.h"
#include "PhysicsEngine/SphylElem.h"
#include "ReferenceSkeleton.h"
#include "ToolContextInterfaces.h"

#define LOCTEXT_NAMESPACE "DataflowEditBodyShapesTool"

void UDataflowEditBodyShapesToolProperties::ResetSelected()
{
	if(UDataflowEditBodyShapesTool* const Tool = ToolWeak.Get())
	{
		Tool->ResetSelectedShapes();
	}
}

void UDataflowEditBodyShapesToolProperties::ResetAll()
{
	if(UDataflowEditBodyShapesTool* const Tool = ToolWeak.Get())
	{
		Tool->ResetAllShapes();
	}
}

void UDataflowEditBodyShapesToolBuilder::GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject,
	TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const
{
	// Collision shapes are only meaningful against the 3D surface.
	// Matches UE::Dataflow::FDataflowConstruction3DViewMode::Name, which lives in a module we cannot include from here.
	static const FName Construction3DViewModeName = TEXT("3DView");

	const UE::Dataflow::FRenderingViewModeFactory& Factory = UE::Dataflow::FRenderingViewModeFactory::GetInstance();
	if(const UE::Dataflow::IDataflowConstructionViewMode* const ViewMode = Factory.GetViewMode(Construction3DViewModeName))
	{
		Modes.Add(ViewMode);
	}
}

bool UDataflowEditBodyShapesToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	const UDataflowContextObject* const ContextObject =
		SceneState.ToolManager ? SceneState.ToolManager->GetContextObjectStore()->FindContext<UDataflowContextObject>() : nullptr;

	return ContextObject && ContextObject->GetSelectedNodeOfType<FDataflowEditBodyShapes>();
}

UInteractiveTool* UDataflowEditBodyShapesToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDataflowEditBodyShapesTool* const Tool = NewObject<UDataflowEditBodyShapesTool>(SceneState.ToolManager);
	Tool->Initialize(SceneState.ToolManager->GetContextObjectStore()->FindContext<UDataflowContextObject>(), SceneState.World);

	return Tool;
}

void UDataflowEditBodyShapesTool::Initialize(UDataflowContextObject* InContextObject, UWorld* InWorld)
{
	ContextObjectWeak = InContextObject;
	WorldWeak = InWorld;
}

FDataflowEditBodyShapes* UDataflowEditBodyShapesTool::GetNode() const
{
	const UDataflowContextObject* const ContextObject = ContextObjectWeak.Get();

	return ContextObject ? ContextObject->GetSelectedNodeOfType<FDataflowEditBodyShapes>() : nullptr;
}

UE::Dataflow::FContext* UDataflowEditBodyShapesTool::GetDataflowContext() const
{
	const UDataflowContextObject* const ContextObject = ContextObjectWeak.Get();

	return ContextObject ? (UE::Dataflow::FContext*)ContextObject->GetDataflowContext().Get() : nullptr;
}

FKAggregateGeom& UDataflowEditBodyShapesTool::GetEditedGeometry() const
{
	check(PhysicsData);
	return PhysicsData->AggGeom;
}

bool UDataflowEditBodyShapesTool::BuildGeneratedGeometry()
{
	GeneratedGeometry.EmptyElements();
	FlatShapes.Reset();

	if(!GeneratedState.HasData())
	{
		return false;
	}

	const USkeletalMesh* const Mesh = GeneratedState.GetMesh();

	if(!Mesh)
	{
		return false;
	}

	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();

	int32 NumScaledBonesSkipped = 0;

	// Type-major, then body order: that is the order UCollisionPrimitivesMechanic numbers primitives
	// in, and the index it hands back is only resolvable to a body while the two agree.
	for(const EAggCollisionShape::Type ShapeType : UE::Chaos::RigidAsset::GetEditableShapeTypes())
	{
		for(const TObjectPtr<const USkeletalBodySetup> Body : GeneratedState.GetBodies())
		{
			if(!Body)
			{
				continue;
			}

			const int32 BoneIndex = RefSkeleton.FindBoneIndex(Body->BoneName);

			if(BoneIndex == INDEX_NONE)
			{
				continue;
			}

			const FTransform BoneTransform = RefSkeleton.GetBoneAbsoluteTransform(BoneIndex);

			// Boxes and capsules store a centre and a rotation but no scale, so a scaled bone cannot
			// be folded into them and divided back out without deforming the shape.
			if(!BoneTransform.GetScale3D().Equals(FVector::OneVector))
			{
				++NumScaledBonesSkipped;
				continue;
			}

			const int32 NumElements = Body->AggGeom.GetElementCount(ShapeType);

			for(int32 Index = 0; Index < NumElements; ++Index)
			{
				const FKShapeElem* const Element = Body->AggGeom.GetElement(ShapeType, Index);

				if(!Element)
				{
					continue;
				}

				UE::Chaos::RigidAsset::AppendElement(GeneratedGeometry, *Element);

				const int32 FlatTypeIndex = GeneratedGeometry.GetElementCount(ShapeType) - 1;

				if(FKShapeElem* const Appended = GeneratedGeometry.GetElement(ShapeType, FlatTypeIndex))
				{
					UE::Chaos::RigidAsset::SetElementTransform(*Appended, Element->GetTransform() * BoneTransform);
				}

				FlatShapes.Add({ Body->BoneName, ShapeType, Index, FlatTypeIndex, BoneTransform });
			}
		}
	}

	if(NumScaledBonesSkipped > 0)
	{
		GetToolManager()->DisplayMessage(
			FText::Format(LOCTEXT("ScaledBonesSkipped", "{0} bone(s) with a scaled reference transform are not editable and have been left out."),
				FText::AsNumber(NumScaledBonesSkipped)),
			EToolMessageLevel::UserWarning);
	}

	return !FlatShapes.IsEmpty();
}

void UDataflowEditBodyShapesTool::Setup()
{
	UInteractiveTool::Setup();

	SetToolDisplayName(LOCTEXT("ToolName", "Edit Body Shapes"));

	Properties = NewObject<UDataflowEditBodyShapesToolProperties>(this);
	Properties->ToolWeak = this;
	AddToolPropertySource(Properties);

	FDataflowEditBodyShapes* const Node = GetNode();
	UE::Dataflow::FContext* const Context = GetDataflowContext();

	if(!Node || !Context)
	{
		return;
	}

	GeneratedState = Node->GetGeneratedState(*Context);

	if(!BuildGeneratedGeometry())
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("NoEditableShapes", "This node has no editable collision shapes. Generate geometry upstream first."),
			EToolMessageLevel::UserWarning);
		return;
	}

	PhysicsData = MakeShared<FPhysicsDataCollection>();
	PhysicsData->AggGeom = GeneratedGeometry;

	ExistingOverrides = Node->GetShapeOverrides(*Context);
	ResetShapes.Reset();

	// Start from the overrides already on the node so that reopening the tool refines the previous
	// pass rather than discarding it.
	for(const FRigidAssetShapeOverride& Override : ExistingOverrides)
	{
		const int32 FlatIndex = FlatShapes.IndexOfByPredicate([&Override](const FFlatShape& Flat)
		{
			return Flat.BoneName == Override.BoneName && Flat.ShapeType == Override.ShapeType && Flat.ShapeIndex == Override.ShapeIndex;
		});

		if(FlatIndex == INDEX_NONE)
		{
			continue;
		}

		const FFlatShape& Flat = FlatShapes[FlatIndex];
		FKShapeElem* const Target = PhysicsData->AggGeom.GetElement(Flat.ShapeType, Flat.FlatTypeIndex);

		if(Target && UE::Chaos::RigidAsset::CopySingleElement(Override.Shape, Flat.ShapeType, *Target))
		{
			UE::Chaos::RigidAsset::SetElementTransform(*Target, Target->GetTransform() * Flat.BoneTransform);
		}
	}

	PrimitivesMechanic = NewObject<UDataflowCollisionPrimitivesMechanic>(this);

	// Symmetric extents move both faces of a box at once, which is rarely what you want when
	// fitting a collider to a limb. Must be set before Setup builds the gizmos.
	PrimitivesMechanic->SetPerFaceResize(true);

	// The gizmo's own pale green disappears against a lit surface.
	PrimitivesMechanic->SetIntervalHandleColor(FLinearColor(1.0f, 0.55f, 0.1f));
	PrimitivesMechanic->Setup(this);
	PrimitivesMechanic->SetSolidHitTesting(Properties->bSelectThroughSurface);
	PrimitivesMechanic->SetWorld(WorldWeak.Get());

	// Everything was flattened into component space, so the mechanic gets an identity placement and
	// the mesh's own bounds to size its interaction against.
	FBox MeshBoundsBox(ForceInit);

	if(const USkeletalMesh* const Mesh = GeneratedState.GetMesh())
	{
		MeshBoundsBox = Mesh->GetBounds().GetBox();
	}

	const UE::Geometry::FAxisAlignedBox3d MeshBounds(MeshBoundsBox.Min, MeshBoundsBox.Max);

	PrimitivesMechanic->Initialize(PhysicsData, MeshBounds, FTransform3d::Identity);

	// The construction scene's components are hidden for the life of the tool, so the mesh and the
	// solid shapes have to come from here instead.
	BuildPreviewGeometry(GeneratedState.GetMesh());

	PrimitivesMechanic->OnCollisionGeometryChanged.AddWeakLambda(this, [this]()
	{
		bGeometryEdited = true;
		RefreshSelectedShapeProperties();

		// Only the selection can have moved, and a drag fires this every tick.
		RefreshPreviewSolids();
	});

	PrimitivesMechanic->OnSelectionChanged.AddWeakLambda(this, [this]()
	{
		RefreshSelectedShapeProperties();

		// Selection drives the solids' colour, so every shape has to be reconsidered.
		RefreshPreviewSolids();
	});

	GetToolManager()->DisplayMessage(
		LOCTEXT("OnStartTool", "Select a collision shape to move, rotate or resize it. Accept to write the result onto the node."),
		EToolMessageLevel::UserNotification);
}

void UDataflowEditBodyShapesTool::BuildPreviewGeometry(USkeletalMesh* Mesh)
{
	UWorld* const World = WorldWeak.Get();

	if(!World)
	{
		return;
	}

	PreviewGeometry = NewObject<UPreviewGeometry>(this);
	PreviewGeometry->CreateInWorld(World, FTransform::Identity);

	if(Mesh)
	{
		// UPreviewGeometry only manages triangle, line and point sets, so the mesh is attached to
		// its actor by hand.
		USkeletalMeshComponent* const MeshComponent = NewObject<USkeletalMeshComponent>(PreviewGeometry->GetActor());
		MeshComponent->SetupAttachment(PreviewGeometry->GetActor()->GetRootComponent());
		MeshComponent->RegisterComponent();

		// The shapes are placed with reference-skeleton transforms, so the surface has to stay in
		// the reference pose. A post-process graph would deform it away from that.
		MeshComponent->SetSkeletalMesh(Mesh);
		MeshComponent->SetDisablePostProcessBlueprint(true);
		MeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}

	// Matches what UDataflowPhysicsAssetStateRenderSettings draws outside the tool, so the shapes
	// do not change appearance as the tool opens.
	SolidShapeMaterial = ToolSetupUtil::GetTransparentSculptMaterial(
		GetToolManager(), FLinearColor(0.3f, 0.6f, 1.0f), 0.6, /*bTwoSided*/ true);

	RefreshPreviewSolids();
}

void UDataflowEditBodyShapesTool::RefreshPreviewSolids()
{
	if(!PreviewGeometry || !PhysicsData || !SolidShapeMaterial)
	{
		return;
	}

	UE::Geometry::FSimpleCollisionTriangulationSettings TriangulationSettings;
	TriangulationSettings.InitFromSphereResolution(16);
	TriangulationSettings.bApproximateLevelSetWithCubes = false;

	UE::Geometry::ConvertSimpleCollisionToDynamicMeshes(
		PhysicsData->AggGeom, FVector::OneVector,
		[this](int32 ShapeIndex, const FKShapeElem& ShapeElem, UE::Geometry::FDynamicMesh3& Mesh)
		{
			const FColor Color = PrimitivesMechanic && PrimitivesMechanic->GetSelectedPrimitiveIDs().Contains(ShapeIndex)
				? FColor(255, 160, 40)
				: FColor(80, 150, 255);

			PreviewGeometry->CreateOrUpdateTriangleSet(FString::Printf(TEXT("Shape %d"), ShapeIndex), 1,
				[this, &Mesh, Color](int32 Index, TArray<FRenderableTriangle>& TrisOut)
				{
					const UE::Geometry::FDynamicMeshNormalOverlay* const Normals =
						Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryNormals() : nullptr;

					TrisOut.Reserve(Mesh.TriangleCount());

					for(const int32 TriangleID : Mesh.TriangleIndicesItr())
					{
						const UE::Geometry::FIndex3i MeshTri = Mesh.GetTriangle(TriangleID);
						FRenderableTriangle& RenderTri = TrisOut.Emplace_GetRef();
						RenderTri.Material = SolidShapeMaterial;

						FRenderableTriangleVertex* TriVerts[3]{ &RenderTri.Vertex0, &RenderTri.Vertex1, &RenderTri.Vertex2 };

						for(int32 SubIndex = 0; SubIndex < 3; ++SubIndex)
						{
							FVector3f Normal(0.0f, 0.0f, 1.0f);

							if(Normals)
							{
								Normals->GetTriElement(TriangleID, SubIndex, Normal);
							}

							TriVerts[SubIndex]->Position = Mesh.GetVertex(MeshTri[SubIndex]);
							TriVerts[SubIndex]->Color = Color;
							TriVerts[SubIndex]->Normal = (FVector)Normal;
							TriVerts[SubIndex]->UV = FVector2D::ZeroVector;
						}
					}
				}, Mesh.TriangleCount());
		},
		TriangulationSettings);
}

void UDataflowEditBodyShapesTool::Shutdown(EToolShutdownType ShutdownType)
{
	if(ShutdownType == EToolShutdownType::Accept)
	{
		FDataflowEditBodyShapes* const Node = GetNode();
		UDataflowContextObject* const ContextObject = ContextObjectWeak.Get();

		if(Node && ContextObject)
		{
			int32 NumPruned = 0;
			TArray<FRigidAssetShapeOverride> Overrides = GatherOverrides(NumPruned);

			if(NumPruned > 0)
			{
				GetToolManager()->DisplayMessage(
					FText::Format(LOCTEXT("PrunedStaleOverrides", "Dropped {0} override(s) whose collision shape no longer exists upstream."),
						FText::AsNumber(NumPruned)),
					EToolMessageLevel::UserWarning);
			}

			GetToolManager()->BeginUndoTransaction(LOCTEXT("EditBodyShapesTransaction", "Edit Body Shapes"));

			// Recorded before the save, because the change captures the snapshot set as it stands
			// and restoring it has to drop the snapshot the save is about to add.
			if(UDataflow* const Dataflow = ContextObject->GetDataflowAsset())
			{
				GetToolManager()->GetContextTransactionsAPI()->AppendChange(Dataflow,
					FDataflowEditBodyShapes::MakeSnapshotChange(*Node, ContextObject->GetDataflowContext()),
					LOCTEXT("EditBodyShapesChange", "Edit Body Shapes"));
			}

			Node->SaveShapeOverrides(*GetDataflowContext(), Overrides);

			GetToolManager()->EndUndoTransaction();
		}
	}

	if(PrimitivesMechanic)
	{
		PrimitivesMechanic->OnCollisionGeometryChanged.RemoveAll(this);
		PrimitivesMechanic->OnSelectionChanged.RemoveAll(this);
		PrimitivesMechanic->Shutdown();
	}

	if(PreviewGeometry)
	{
		// Not optional: UPreviewGeometry's destructor ensures if its actor is still attached.
		PreviewGeometry->Disconnect();
		PreviewGeometry = nullptr;
	}

	UInteractiveTool::Shutdown(ShutdownType);
}

TArray<FRigidAssetShapeOverride> UDataflowEditBodyShapesTool::GatherOverrides(int32& OutNumPruned) const
{
	TArray<FRigidAssetShapeOverride> Overrides;
	OutNumPruned = 0;

	if(!PhysicsData)
	{
		return Overrides;
	}

	const FKAggregateGeom& EditedGeometry = PhysicsData->AggGeom;

	auto AddressesFlatShape = [](const FRigidAssetShapeOverride& Override, const FFlatShape& Flat)
	{
		return Override.BoneName == Flat.BoneName && Override.ShapeType == Flat.ShapeType && Override.ShapeIndex == Flat.ShapeIndex;
	};

	for(int32 FlatIndex = 0; FlatIndex < FlatShapes.Num(); ++FlatIndex)
	{
		const FFlatShape& Flat = FlatShapes[FlatIndex];
		const FKShapeElem* const EditedElement = EditedGeometry.GetElement(Flat.ShapeType, Flat.FlatTypeIndex);
		const FKShapeElem* const GeneratedElement = GeneratedGeometry.GetElement(Flat.ShapeType, Flat.FlatTypeIndex);

		if(!EditedElement || !GeneratedElement)
		{
			continue;
		}

		if(UE::Chaos::RigidAsset::AreElementsEquivalent(*EditedElement, *GeneratedElement))
		{
			// Agreeing with the generator is not the same as being reset. An override left in place
			// has to survive, or the shape silently goes back to tracking its generator.
			if(!ResetShapes.Contains(FlatIndex))
			{
				if(const FRigidAssetShapeOverride* const Existing = ExistingOverrides.FindByPredicate(
					[&AddressesFlatShape, &Flat](const FRigidAssetShapeOverride& Candidate) { return AddressesFlatShape(Candidate, Flat); }))
				{
					Overrides.Add(*Existing);
				}
			}

			continue;
		}

		FRigidAssetShapeOverride& Override = Overrides.AddDefaulted_GetRef();
		Override.BoneName = Flat.BoneName;
		Override.ShapeType = Flat.ShapeType;
		Override.ShapeIndex = Flat.ShapeIndex;
		UE::Chaos::RigidAsset::MakeSingleElementAggregate(*EditedElement, Override.Shape);

		// Bodies hold their elements in bone space, so the bone transform baked in at flatten time
		// comes back out here.
		if(FKShapeElem* const Stored = Override.Shape.GetElement(Flat.ShapeType, 0))
		{
			UE::Chaos::RigidAsset::SetElementTransform(*Stored, EditedElement->GetTransform() * Flat.BoneTransform.Inverse());
		}
	}

	// Accept replaces the node's array wholesale, so overrides this tool never flattened - a bone
	// skipped for having a scaled reference transform, an element type it does not handle - have to
	// be carried across or editing something else entirely would drop them.
	for(const FRigidAssetShapeOverride& Existing : ExistingOverrides)
	{
		const bool bRepresented = FlatShapes.ContainsByPredicate(
			[&AddressesFlatShape, &Existing](const FFlatShape& Flat) { return AddressesFlatShape(Existing, Flat); });

		if(bRepresented)
		{
			continue;
		}

		// Not being flattened is not the same as being stale. Keep it while the body still has the
		// element it names; drop it once the generator has taken that element away, which is the
		// case the node otherwise warns about on every evaluation.
		const USkeletalBodySetup* const Body = GeneratedState.GetBody(Existing.BoneName);

		if(Body && Body->AggGeom.GetElement(Existing.ShapeType, Existing.ShapeIndex))
		{
			Overrides.Add(Existing);
		}
		else
		{
			++OutNumPruned;
		}
	}

	return Overrides;
}

bool UDataflowEditBodyShapesTool::CanAccept() const
{
	return bGeometryEdited && GetNode() && GetDataflowContext();
}

int32 UDataflowEditBodyShapesTool::GetSoleSelectedPrimitive() const
{
	if(!PrimitivesMechanic)
	{
		return INDEX_NONE;
	}

	const TSet<int32>& Selected = PrimitivesMechanic->GetSelectedPrimitiveIDs();

	if(Selected.Num() != 1)
	{
		return INDEX_NONE;
	}

	const int32 PrimitiveID = *Selected.CreateConstIterator();

	return FlatShapes.IsValidIndex(PrimitiveID) ? PrimitiveID : INDEX_NONE;
}

void UDataflowEditBodyShapesTool::RefreshSelectedShapeProperties()
{
	if(!Properties)
	{
		return;
	}

	const int32 FlatIndex = GetSoleSelectedPrimitive();

	if(FlatIndex == INDEX_NONE)
	{
		Properties->BoneName = NAME_None;
		Properties->ShapeType = EAggCollisionShape::Unknown;
		return;
	}

	const FFlatShape& Flat = FlatShapes[FlatIndex];
	Properties->BoneName = Flat.BoneName;
	Properties->ShapeType = Flat.ShapeType;

	const FKShapeElem* const Element = GetEditedGeometry().GetElement(Flat.ShapeType, Flat.FlatTypeIndex);

	if(!Element)
	{
		return;
	}

	switch(Flat.ShapeType)
	{
	case EAggCollisionShape::Sphere:
		Properties->Radius = static_cast<const FKSphereElem*>(Element)->Radius;
		break;
	case EAggCollisionShape::Box:
	{
		const FKBoxElem* const Box = static_cast<const FKBoxElem*>(Element);
		Properties->Dimensions = FVector(Box->X, Box->Y, Box->Z);
		break;
	}
	case EAggCollisionShape::Sphyl:
	{
		const FKSphylElem* const Sphyl = static_cast<const FKSphylElem*>(Element);
		Properties->Radius = Sphyl->Radius;
		Properties->Length = Sphyl->Length;
		break;
	}
	default:
		break;
	}
}

void UDataflowEditBodyShapesTool::ApplyEditedDimensions()
{
	const int32 FlatIndex = GetSoleSelectedPrimitive();

	if(FlatIndex == INDEX_NONE)
	{
		return;
	}

	const FFlatShape& Flat = FlatShapes[FlatIndex];
	FKShapeElem* const Element = GetEditedGeometry().GetElement(Flat.ShapeType, Flat.FlatTypeIndex);

	if(!Element)
	{
		return;
	}

	switch(Flat.ShapeType)
	{
	case EAggCollisionShape::Sphere:
		static_cast<FKSphereElem*>(Element)->Radius = Properties->Radius;
		break;
	case EAggCollisionShape::Box:
	{
		FKBoxElem* const Box = static_cast<FKBoxElem*>(Element);
		Box->X = Properties->Dimensions.X;
		Box->Y = Properties->Dimensions.Y;
		Box->Z = Properties->Dimensions.Z;
		break;
	}
	case EAggCollisionShape::Sphyl:
	{
		FKSphylElem* const Sphyl = static_cast<FKSphylElem*>(Element);
		Sphyl->Radius = Properties->Radius;
		Sphyl->Length = Properties->Length;
		break;
	}
	default:
		return;
	}

	bGeometryEdited = true;
	PrimitivesMechanic->RefreshFromEditedGeometry();
	RefreshPreviewSolids();
}

void UDataflowEditBodyShapesTool::ResetSelectedShapes()
{
	if(!PrimitivesMechanic || !PhysicsData)
	{
		return;
	}

	for(const int32 PrimitiveID : PrimitivesMechanic->GetSelectedPrimitiveIDs())
	{
		if(!FlatShapes.IsValidIndex(PrimitiveID))
		{
			continue;
		}

		const FFlatShape& Flat = FlatShapes[PrimitiveID];
		FKShapeElem* const Target = PhysicsData->AggGeom.GetElement(Flat.ShapeType, Flat.FlatTypeIndex);
		const FKShapeElem* const Source = GeneratedGeometry.GetElement(Flat.ShapeType, Flat.FlatTypeIndex);

		ResetShapes.Add(PrimitiveID);

		if(Target && Source)
		{
			FKAggregateGeom SingleElement;
			UE::Chaos::RigidAsset::MakeSingleElementAggregate(*Source, SingleElement);
			UE::Chaos::RigidAsset::CopySingleElement(SingleElement, Flat.ShapeType, *Target);
		}
	}

	bGeometryEdited = true;
	RefreshSelectedShapeProperties();
	PrimitivesMechanic->RefreshFromEditedGeometry();
	RefreshPreviewSolids();
}

void UDataflowEditBodyShapesTool::ResetAllShapes()
{
	if(!PrimitivesMechanic || !PhysicsData)
	{
		return;
	}

	PhysicsData->AggGeom = GeneratedGeometry;

	for(int32 FlatIndex = 0; FlatIndex < FlatShapes.Num(); ++FlatIndex)
	{
		ResetShapes.Add(FlatIndex);
	}

	bGeometryEdited = true;
	RefreshSelectedShapeProperties();
	PrimitivesMechanic->RefreshFromEditedGeometry();
	RefreshPreviewSolids();
}

void UDataflowEditBodyShapesTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	if(PropertySet != Properties)
	{
		return;
	}

	static const FName SelectThroughSurfaceName =
		GET_MEMBER_NAME_CHECKED(UDataflowEditBodyShapesToolProperties, bSelectThroughSurface);

	if(Property && Property->GetFName() == SelectThroughSurfaceName)
	{
		if(PrimitivesMechanic)
		{
			PrimitivesMechanic->SetSolidHitTesting(Properties->bSelectThroughSurface);
		}

		return;
	}

	ApplyEditedDimensions();
}

void UDataflowEditBodyShapesTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	if(PrimitivesMechanic)
	{
		PrimitivesMechanic->Render(RenderAPI);
	}
}

void UDataflowEditBodyShapesTool::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	if(PrimitivesMechanic)
	{
		PrimitivesMechanic->DrawHUD(Canvas, RenderAPI);
	}
}

#undef LOCTEXT_NAMESPACE
