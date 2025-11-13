// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementBase.h"
#include "CoreTypes.h"
#include "EditorGizmos/EditorGizmoElementShared.h"
#include "UObject/Object.h"

#include "GizmoDebugBase.generated.h"

class UGizmoDebugProvider;
class UGizmoElementGroupBase;
class UGizmoViewContext;

using FGizmoDebugObjectVariant = TVariant<const UGizmoElementBase*, const UInteractiveGizmo*>;

namespace UE::Editor::InteractiveToolsFramework
{
	namespace Private
	{
		template <class StoredType, class DerivedType
		UE_REQUIRES(
			std::is_base_of_v<UObject, std::decay_t<StoredType>>
			&& std::is_base_of_v<std::decay_t<StoredType>, std::decay_t<DerivedType>>)>
		const DerivedType* GetVariantAs(const FGizmoDebugObjectVariant& InObject)
		{
			using DecayedStoredType = std::decay_t<StoredType>;
			using DecayedDerivedType = std::decay_t<DerivedType>;

			auto StoredValue = InObject.TryGet<const DecayedStoredType*>();
			if (!StoredValue || !*StoredValue)
			{
				UE_LOG(LogTemp, Error, TEXT("GizmoDebugObjectVariant is not a %s"), *DecayedStoredType::StaticClass()->GetName());
				return nullptr;
			}

			auto TypedValue = Cast<DecayedDerivedType>(*StoredValue);
			if (!TypedValue)
			{
				UE_LOG(LogTemp, Error, TEXT("GizmoDebugObjectVariant is not a %s"), *DecayedDerivedType::StaticClass()->GetName());
				return nullptr;
			}

			return TypedValue;
		}
	}

	namespace Internal
	{
		template <class GizmoElementType UE_REQUIRES(std::is_base_of_v<UGizmoElementBase, GizmoElementType>)>
		const GizmoElementType* GetVariantAsGizmoElement(const FGizmoDebugObjectVariant& InObject)
		{
			return Private::GetVariantAs<UGizmoElementBase, GizmoElementType>(InObject);
		}

		template <class GizmoType UE_REQUIRES(std::is_base_of_v<UInteractiveGizmo, GizmoType>)>
		const GizmoType* GetVariantAsGizmo(const FGizmoDebugObjectVariant& InObject)
		{
			return Private::GetVariantAs<UInteractiveGizmo, GizmoType>(InObject);
		}
	}
}

/**
 * This Debug object provides various Debug features for an FGizmoDebugObjectVariant, as specified by GetSupportedClass,
 */
UCLASS(Transient, Abstract, MinimalAPI)
class UGizmoDebugBase : public UObject
{
	GENERATED_BODY()

public:
	UGizmoDebugBase();

	/** The supported Class (specified in FGizmoDebugObjectVariant). */
	virtual TSubclassOf<UObject> GetSupportedClass() const PURE_VIRTUAL(UGizmoElementDebugBase::GetSupportedClass, return { };);

	/** General Draw functionality. Override specialized functions where present (ie. DrawHitGeometry). */
	virtual void Draw(const FGizmoDebugObjectVariant& InObject, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const;

	/** General Draw functionality. Override specialized functions where present (ie. DrawHitGeometry). */
	virtual void DrawCanvas(const FGizmoDebugObjectVariant& InObject, const UGizmoDebugProvider* InDebugProvider, FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const;

	virtual void DrawHitGeometry(const FGizmoDebugObjectVariant& InObject, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const PURE_VIRTUAL(UGizmoElementDebugBase::DrawHitGeometry, { });

protected:
	TObjectPtr<const UMaterialInterface> GetMaterial() const;

private:
	UPROPERTY()
	TObjectPtr<UMaterialInterface> Material;
};

/** Extends UGizmoDebugBase with UGizmoElement specific functionality. */
UCLASS(Transient, Abstract, MinimalAPI)
class UGizmoElementDebugBase : public UGizmoDebugBase
{
	GENERATED_BODY()

public:
	virtual void Draw(const FGizmoDebugObjectVariant& InObject, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const override;
	virtual void DrawHitGeometry(const FGizmoDebugObjectVariant& InObject, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const override;
	
protected:
	virtual void DrawElement(const UGizmoElementBase* InElement, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const;
	virtual void DrawElementHitGeometry(const UGizmoElementBase* InObject, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const PURE_VIRTUAL(UGizmoElementDebugBase, { });

	virtual bool UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const;

	/** Returns the color for the element, based on its current state. */
	virtual FLinearColor GetElementColor(const UGizmoElementBase* InElement) const;
};

/**
 * 
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementGroupDebug
	: public UGizmoElementDebugBase
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UObject> GetSupportedClass() const override;

protected:
	virtual void DrawElement(const UGizmoElementBase* InElement, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const override;
	virtual void DrawElementHitGeometry(const UGizmoElementBase* InElement, const UGizmoDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const override;
	virtual bool UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const override;
};
