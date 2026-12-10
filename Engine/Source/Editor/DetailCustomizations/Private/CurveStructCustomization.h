// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Curves/CurveOwnerInterface.h"
#include "Curves/RichCurve.h"
#include "EditorUndoClient.h"
#include "IPropertyTypeCustomization.h"
#include "Input/Reply.h"
#include "Math/Vector2D.h"
#include "Layout/Margin.h"
#include "Templates/SharedPointer.h"

#include "PropertyHandle.h"
#include "UObject/Object.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyHandle;
class SCurveEditor;
class SWindow;
class UObject;
struct FGeometry;
struct FPointerEvent;
struct FRuntimeFloatCurve;

/**
 * Customizes a RuntimeFloatCurve struct to display a Curve Editor
 */
class FCurveStructCustomization : public IPropertyTypeCustomization, public FCurveOwnerInterface, public FEditorUndoClient
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	/**
	 * Destructor
	 */
	virtual ~FCurveStructCustomization();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeHeader( TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils ) override;
	virtual void CustomizeChildren( TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils ) override;

	/** FCurveOwnerInterface interface */
	UE_DEPRECATED(5.6, "Use version taking a TAdderReserverRef")
	virtual TArray<FRichCurveEditInfoConst> GetCurves() const override;
	virtual void GetCurves(TAdderReserverRef<FRichCurveEditInfoConst> Curves) const override;
	virtual TArray<FRichCurveEditInfo> GetCurves() override;
	virtual void ModifyOwner() override;
	virtual TArray<const UObject*> GetOwners() const override;
	virtual void MakeTransactional() override;
	virtual void OnCurveChanged(const TArray<FRichCurveEditInfo>& ChangedCurveEditInfos) override;
	virtual void SetOnCurveChangedIsInteractive(bool bInteractive) override;
	virtual bool HaveCurveAddressesChanged(const TArray<FRichCurveEditInfo>& CachedCurveEditInfos) const override;
	virtual bool IsValidCurve( FRichCurveEditInfo CurveInfo ) override;

	//~ FEditorUndoClient interface
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

private:
	/**
	 * Constructor
	 */
	FCurveStructCustomization();

	/**
	 * Get View Min Input for the Curve Editor
	 */
	float GetViewMinInput() const { return ViewMinInput; }

	/**
	 * Get View Min Input for the Curve Editor
	 */
	float GetViewMaxInput() const { return ViewMaxInput; }

	/**
	 * Get Timeline Length for the Curve Editor
	 */
	float GetTimelineLength() const;

	/** Padding around the curve editor: a gap above and below while it is collapsed, so stacked curve previews stay visually separate */
	FMargin GetCurvePreviewPadding() const;

	/**
	 * Set View Min and Max Inputs for the Curve Editor
	 */
	void SetInputViewRange(float InViewMinInput, float InViewMaxInput);

	/**
	 * Called when RuntimeFloatCurve's External Curve is changed
	 */
	void OnExternalCurveChanged(TSharedRef<IPropertyHandle> CurvePropertyHandle);

	/**
	 * Called when button clicked to create an External Curve
	 */
	FReply OnCreateButtonClicked();

	/**
	 * Whether Create button is enabled
	 */
	bool IsCreateButtonEnabled() const;

	/**
	 * Called when button clicked to convert External Curve to internal curve
	 */
	FReply OnConvertButtonClicked();

	/**
	 * Whether Convert button is enabled
	 */
	bool IsConvertButtonEnabled() const;

	/**
	 * Called when user double clicks on the curve preview to open a full size editor
	 */
	FReply OnCurvePreviewDoubleClick( const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent );

	/** Opens the curve in the pop-out editor (or the asset editor for an external curve) */
	void OpenCurveEditorWindow();

	/**
	 * Copies data from one Rich Curve to another
	 */
	static void CopyCurveData( const FRichCurve* SrcCurve, FRichCurve* DestCurve );

	/**
	 * Destroys the pop out window used for editing internal curves.
	 */
	void DestroyPopOutWindow();

private:
	/** Cached RuntimeFloatCurve struct handle */
	TSharedPtr<IPropertyHandle> StructPropertyHandle;

	/** Cached External Curve handle */
	TSharedPtr<IPropertyHandle> ExternalCurveHandle;

	/** Small preview Curve Editor */
	TSharedPtr<SCurveEditor> CurveWidget;

	/** Window for pop out Curve Editor */
	TWeakPtr<SWindow> CurveEditorWindow;

	/** Cached pointer to the actual RuntimeFloatCurve struct */
	FRuntimeFloatCurve* RuntimeCurve;

	/** Object that owns the RuntimeFloatCurve */
	UObject* Owner;

	/** View Min Input for the Curve Editor */
	float ViewMinInput;

	/** View Max Input for the Curve Editor */
	float ViewMaxInput;

	/** Size of the pop out Curve Editor window */
	static const FVector2D DEFAULT_WINDOW_SIZE;

	/** Whether the current curve change is part of an active drag interaction. */
	bool bIsCurveChangeInteractive = false;
};

namespace UE::CurveCustomization
{
	/**
	 * The id a curve property's editor remembers its collapsed state under for the session. Objects shown through transient
	 * wrappers (e.g. graph node details) are recreated with new names whenever the details refresh, so for those use the
	 * wrapper's class and outer instead, which stay the same (curves on two nodes of the same type then share their state).
	 */
	inline FString GetCollapsedStateId(const UObject* InOwner, const TSharedRef<IPropertyHandle>& InPropertyHandle)
	{
		if (!InOwner)
		{
			return FString();
		}

		const FString OwnerId = InOwner->HasAnyFlags(RF_Transient)
			? FString::Printf(TEXT("%s@%s"), *InOwner->GetClass()->GetPathName(), *GetPathNameSafe(InOwner->GetOuter()))
			: InOwner->GetPathName();
		return OwnerId + TEXT("|") + InPropertyHandle->GeneratePathToProperty();
	}

	/** Curves sharing a parent property (e.g. the curves in one struct) are collapsed/expanded together by shift+click and the arrow's menu */
	inline FString GetCollapseGroupId(const UObject* InOwner, const TSharedRef<IPropertyHandle>& InPropertyHandle)
	{
		const TSharedPtr<IPropertyHandle> ParentHandle = InPropertyHandle->GetParentHandle();
		return ParentHandle.IsValid() ? GetCollapsedStateId(InOwner, ParentHandle.ToSharedRef()) : GetCollapsedStateId(InOwner, InPropertyHandle).LeftChop(InPropertyHandle->GeneratePathToProperty().Len());
	}

	/** The property rows of the curves in each collapse group, so the group's rows can be expanded together (showing their External Curve rows) */
	inline TMap<FString, TArray<TWeakPtr<IPropertyHandle>>>& GetCollapseGroupRows()
	{
		static TMap<FString, TArray<TWeakPtr<IPropertyHandle>>> GroupRows;
		return GroupRows;
	}

	inline void RegisterCollapseGroupRow(const FString& InGroupId, const TSharedRef<IPropertyHandle>& InPropertyHandle)
	{
		if (!InGroupId.IsEmpty())
		{
			TArray<TWeakPtr<IPropertyHandle>>& Rows = GetCollapseGroupRows().FindOrAdd(InGroupId);
			Rows.RemoveAll([](const TWeakPtr<IPropertyHandle>& Row) { return !Row.IsValid(); });
			Rows.AddUnique(InPropertyHandle);
		}
	}

	inline void SetCollapseGroupRowsExpanded(const FString& InGroupId, bool bInExpanded)
	{
		if (const TArray<TWeakPtr<IPropertyHandle>>* Rows = GetCollapseGroupRows().Find(InGroupId))
		{
			for (const TWeakPtr<IPropertyHandle>& Row : TArray<TWeakPtr<IPropertyHandle>>(*Rows))
			{
				if (const TSharedPtr<IPropertyHandle> Handle = Row.Pin(); Handle.IsValid() && Handle->IsExpanded() != bInExpanded)
				{
					Handle->SetExpanded(bInExpanded);
				}
			}
		}
	}
}
