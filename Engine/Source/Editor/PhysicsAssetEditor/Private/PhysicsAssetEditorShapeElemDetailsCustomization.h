// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "IPropertyTypeCustomization.h"
#include "Math/Axis.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FDetailWidgetRow;
class FReply;
class IDetailChildrenBuilder;
class IPropertyHandle;
class SWidget;
class UPhysicsAssetEditorOptions;
template<typename NumericType> struct INumericTypeInterface;

// Class FPhysicsAssetEditorShapeElemDetailsCustomization
//
// Customizes the shape elements (sphere, box, capsule and tapered capsule) of a body in the Physics Asset Editor, replacing
// the Center row with one that can display the center either in the frame of the bone (as stored) or as the offset from
// the bone in the frame of the primitive. The display space is a user setting shared by all shape elements.
//
class FPhysicsAssetEditorShapeElemDetailsCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance(TWeakObjectPtr<UPhysicsAssetEditorOptions> InEditorOptions);

	explicit FPhysicsAssetEditorShapeElemDetailsCustomization(TWeakObjectPtr<UPhysicsAssetEditorOptions> InEditorOptions);

	// IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

private:
	void CustomizeCenterRow(FDetailWidgetRow& CenterRow);
	TSharedRef<SWidget> MakeDisplaySpaceToggleButton();
	TSharedRef<SWidget> MakeCenterComponentWidget(const EAxis::Type Axis);

	bool CanEditCenter() const;
	bool IsDisplayingCenterInPrimitiveSpace() const;
	FReply OnToggleDisplaySpace();

	// Gets the center of each object being edited in the current display space. Returns false if any value is unavailable.
	bool GetDisplayedCenters(TArray<FVector>& OutDisplayedCenters) const;

	// Sets the center of each object being edited from values in the current display space. Expects one value per object.
	void SetDisplayedCenters(const TArray<FVector>& InDisplayedCenters);

	TOptional<FVector::FReal> GetDisplayedCenterComponent(const EAxis::Type Axis) const;
	void OnDisplayedCenterComponentCommitted(const FVector::FReal NewValue, ETextCommit::Type CommitType, const EAxis::Type Axis);

	void OnCopyCenter() const;
	void OnPasteCenter();

	TWeakObjectPtr<UPhysicsAssetEditorOptions> EditorOptions;
	TSharedPtr<IPropertyHandle> CenterPropertyHandle;

	// Shared by the center component boxes so that commits can be compared against the value as it is displayed.
	TSharedRef<INumericTypeInterface<FVector::FReal>> CenterComponentTypeInterface;

	// Null for shapes without a rotation (spheres), in which case both display spaces are equivalent.
	TSharedPtr<IPropertyHandle> RotationPropertyHandle;
};
