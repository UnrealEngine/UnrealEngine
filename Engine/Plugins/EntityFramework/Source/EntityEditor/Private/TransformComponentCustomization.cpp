// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TransformComponentCustomization.h"

#include "AccessSpecifier/VerseAccessSpecifierWidgets.h"
#include "TransformEntityComponent.h"
#include "DetailLayoutBuilder.h"
#include "Editor/UnrealEdEngine.h"
#include "IDetailsView.h"
#include "PropertyHandle.h"
#include "SceneGraphEditorUtil.h"
#include "UnrealEdGlobals.h"
#include "VerseVM/VVMNames.h"

TSharedRef<IDetailCustomization> UE::SceneGraph::FTransformComponentCustomization::MakeInstance()
{
	return MakeShared<FTransformComponentCustomization>();
}

UE::SceneGraph::FTransformComponentCustomization::~FTransformComponentCustomization()
{
	if (OnObjectPropertyChangedHandle.IsValid())
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnObjectPropertyChangedHandle);
	}
}

void UE::SceneGraph::FTransformComponentCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder)
{
	// The base class's CustomizeDetails is intentionally not invoked: it re-categorises every
	// property of the component class, duplicating the LocalTransform row of the default layout.
	UE::EntityEditor::AccessSpecifier::TryAddAccessCategory(DetailLayoutBuilder);

	// Note: Currently, this customization is used for telling the level editor to update the gizmo
	//  position when a transform is changed in the detail panel, much like what is done for actor
	//  components. However, we may move away from this, or issue the notification in a different,
	//  TEDS-mediated way in the future.

	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailLayoutBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);
	TSharedPtr<IPropertyHandle> PropertyHandle = DetailLayoutBuilder.GetProperty(::Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal")), verse::transform_component::StaticClass());
	if (PropertyHandle && PropertyHandle->IsValidHandle())
	{
		PropertyHandle->SetOnChildPropertyValueChanged(FSimpleDelegate::CreateLambda([ObjectsBeingCustomized]() mutable
		{
			// This sync can be deleted either when proxy actors are not used entirely, or
			//  when the GUnrealEd->UpdatePivotLocationForSelection() call below gets its
			//  transforms from TEDS instead of the proxy actors.
			for (TWeakObjectPtr<UObject>& Object : ObjectsBeingCustomized)
			{
				if (Object.IsValid())
				{
					UE::SceneGraphEditorUtil::SyncProxyActorTransform(Cast<verse::component>(Object.Get()));
				}
			}

			// Send similar updates to editor gizmo as FComponentTransformDetails::OnSetTransform.
			// This seems unideal since it means that we would trigger this level editor update
			//  from asset editors, and asset editors have to get notified of the update in some
			//  other way. But this is what is done for actor components, so we'll do the same.
			GUnrealEd->UpdatePivotLocationForSelection();
			GUnrealEd->RedrawLevelEditingViewports();
		}));

		// When the transform is changed externally (e.g., via gizmo), the change bypasses the
		// property node system (goes through UObject::PostEditChangeChainProperty directly), so
		// FPropertyNode::InvalidateCachedState is never called. This leaves the DiffersFromDefault
		// cache stale, preventing the reset-to-default button from updating. Listen for UObject
		// property changes and invalidate the details view's cached state to fix this.
		TWeakPtr<IDetailsView> WeakDetailsView = DetailLayoutBuilder.GetDetailsViewSharedPtr();
		OnObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
			[ObjectsBeingCustomized, WeakDetailsView](UObject* Object, FPropertyChangedEvent&)
			{
				TSharedPtr<IDetailsView> DetailsView = WeakDetailsView.Pin();
				if (!DetailsView)
				{
					return;
				}
				for (const TWeakObjectPtr<UObject>& CustomizedObject : ObjectsBeingCustomized)
				{
					if (CustomizedObject.Get() == Object)
					{
						DetailsView->InvalidateCachedState();
						return;
					}
				}
			});
	}
}
